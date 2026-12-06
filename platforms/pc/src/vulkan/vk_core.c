/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Vulkan's base on the PC (docs/PORTING_PC.md "Window, display and Vulkan (step D2)"): the instance (with the Khronos
 * validation layer and its synchronisation checks on request), the GPU and its queue, the device with what the renderer
 * needs of Vulkan 1.3 (dynamic rendering, synchronization2, the extended dynamic state of 1.3, descriptor indexing,
 * buffer device addresses, BC textures, anisotropy), the depth format and the screen's samples (the game's D24X8 and
 * FSAA, spec_pc_video 1.5, 1.8, 7.2), the swapchain of the window and its present mode (VSync).
 */
#include "vk_int.h"

#include "../platform/pc.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <vulkan/vulkan_win32.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* VK_EXT_full_screen_exclusive (vulkan_win32.h), loaded when the device has it. */
static PFN_vkAcquireFullScreenExclusiveModeEXT vk_acquire_fse;
/* VK_EXT_device_fault and VK_EXT_external_memory_host, loaded when the device has them. */
static PFN_vkGetDeviceFaultInfoEXT vk_fault_info;
static PFN_vkSetDebugUtilsObjectNameEXT vk_set_name;
PFN_vkGetMemoryHostPointerPropertiesEXT vk_host_pointer_properties;
/* VK_NV_device_diagnostic_checkpoints, loaded with the diagnostic option Checkpoints. */
PFN_vkCmdSetCheckpointNV vk_cmd_checkpoint;
PFN_vkGetQueueCheckpointDataNV vk_checkpoint_data;

/* The functions are loaded from the loader SDL opens (SDL_Vulkan_GetVkGetInstanceProcAddr): nothing links against
   vulkan-1.lib, and a PC without Vulkan gets a message instead of a missing DLL. */
#define VK_DEFINE(f) PFN_##f f;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
VK_GLOBAL(VK_DEFINE)
VK_INSTANCE(VK_DEFINE)
VK_DEVICE(VK_DEFINE)
#undef VK_DEFINE

VkCore VC;

/* The device lost (a reset of the GPU or of the program's work by its driver: on Windows the driver's own events in the
   System log). The game, under Direct3D 9, meets it at its presentation (sub_5FF150, spec_finitions_pc 6.3):
   D3DERR_DEVICELOST, then, at each presentation, TestCooperativeLevel; once it says D3DERR_DEVICENOTRESET, the game lets
   its video memory go, calls Reset with the same parameters, restores its render targets (cleared) and its buffers,
   Direct3D 9 its managed textures, and it draws again; the session never stops. rfpc does the same with Vulkan: the loss
   is noted here (once a loss), nothing more is drawn, and at the frame's end the device is made again with everything
   it held (vk_frame.c). 18 November 2026: a picture frozen at Orchard Lake, nvlddmkm event 153 x 93 at the same second. */
void vk_core_lost(VkResult r, const char *where, unsigned frame) {
    if (r != VK_ERROR_DEVICE_LOST || VC.lost) return;
    VC.lost = 1;
    VC.lost_frame = frame;
    VC.losses++;
    pc_log("vulkan: VK_ERROR_DEVICE_LOST at %s, frame %u (loss %u): the device is made again at the frame's end, as the game's "
           "Reset; the session goes on",
           where, frame, VC.losses);
    if (!VC.simulated) vk_core_fault();
    /* with the option Checkpoints: the draws the GPU was at (after the test command too, to see the lines) */
    vk_frame_checkpoints();
}

/* What the driver tells of the loss (VK_EXT_device_fault): its description, the addresses it names and its own codes.
   For the cause of a reset: a fault of the program's work (an address read or written outside its memory) or a time out. */
void vk_core_fault(void) {
    VkDeviceFaultCountsEXT n;
    VkDeviceFaultInfoEXT info;
    VkDeviceFaultAddressInfoEXT addr[16];
    VkDeviceFaultVendorInfoEXT vend[16];
    VkResult r;
    uint32_t i;
    if (!VC.fault || !vk_fault_info || !VC.device) return;
    memset(&n, 0, sizeof(n));
    n.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_COUNTS_EXT;
    r = vk_fault_info(VC.device, &n, 0);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
        pc_log("vulkan: device fault: nothing said (%s)", vk_result_name(r));
        return;
    }
    if (n.addressInfoCount > 16) n.addressInfoCount = 16;
    if (n.vendorInfoCount > 16) n.vendorInfoCount = 16;
    n.vendorBinarySize = 0;
    memset(&info, 0, sizeof(info));
    info.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_EXT;
    info.pAddressInfos = n.addressInfoCount ? addr : 0;
    info.pVendorInfos = n.vendorInfoCount ? vend : 0;
    r = vk_fault_info(VC.device, &n, &info);
    if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
        pc_log("vulkan: device fault: nothing said (%s)", vk_result_name(r));
        return;
    }
    pc_log("vulkan: device fault: \"%s\", %u addresses, %u vendor codes", info.description, n.addressInfoCount, n.vendorInfoCount);
    for (i = 0; i < n.addressInfoCount; i++) {
        const char *kind = addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_NONE_EXT                     ? "none"
                           : addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT           ? "invalid read"
                           : addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT          ? "invalid write"
                           : addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT        ? "invalid execution"
                           : addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_UNKNOWN_EXT ? "instruction pointer (unknown)"
                           : addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_INVALID_EXT ? "instruction pointer (invalid)"
                           : addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_INSTRUCTION_POINTER_FAULT_EXT ? "instruction pointer (fault)"
                                                                                                         : "?";
        pc_log("vulkan: device fault: address %s 0x%016llx (within 0x%llx)", kind, (unsigned long long)addr[i].reportedAddress,
               (unsigned long long)addr[i].addressPrecision);
        /* with Checkpoints: what held that address, from the driver's own report of its bindings */
        if (addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_READ_INVALID_EXT || addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_WRITE_INVALID_EXT ||
            addr[i].addressType == VK_DEVICE_FAULT_ADDRESS_TYPE_EXECUTE_INVALID_EXT)
            vk_core_addr_report(addr[i].reportedAddress, addr[i].addressPrecision, kind);
    }
    for (i = 0; i < n.vendorInfoCount; i++)
        pc_log("vulkan: device fault: vendor \"%s\" code 0x%llx data 0x%llx", vend[i].description, (unsigned long long)vend[i].vendorFaultCode,
               (unsigned long long)vend[i].vendorFaultData);
}

const char *vk_result_name(VkResult r) {
    switch (r) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_INCOMPLETE: return "VK_INCOMPLETE";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_INVALID_EXTERNAL_HANDLE: return "VK_ERROR_INVALID_EXTERNAL_HANDLE";
    case VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT: return "VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT";
    default: return "VkResult";
    }
}

/* ---- the GPU addresses the driver binds and lets go of (the diagnostic option Checkpoints) ----
   VK_EXT_device_address_binding_report: the driver tells the messenger each range of GPU addresses it maps for an
   object (a memory allocation, its own internal ones too) and each it unmaps. The last ADDR_RING are kept, with the
   object's name (vk_core_name: the port's pages, chunks, images) and the frame; at a loss the fault's address is looked
   up: the object that holds it, or the one that held it and when it was let go of (docs/PORTING_PC.md "The low
   address of the losses: what held it"). The callback can come from any thread (an allocation in the background
   pipelines' thread): a slot is taken by an atomic count, its fields written, then published. */
typedef struct AddrEvent {
    uint64_t base, size, handle;
    uint32_t frame;
    int32_t type;        /* VkObjectType */
    uint8_t unbind, ok;  /* ok: written whole */
    char name[48];
} AddrEvent;
enum { ADDR_RING = 1 << 16 };
static AddrEvent *g_addr;
static uint64_t g_addr_n; /* events so far (atomic) */

static void addr_record(const VkDeviceAddressBindingCallbackDataEXT *b, const VkDebugUtilsMessengerCallbackDataEXT *data) {
    uint64_t k;
    AddrEvent *e;
    if (!g_addr) return;
    k = __atomic_fetch_add(&g_addr_n, 1, __ATOMIC_ACQ_REL);
    e = &g_addr[k % ADDR_RING];
    __atomic_store_n(&e->ok, 0, __ATOMIC_RELEASE);
    e->base = b->baseAddress;
    e->size = b->size;
    e->unbind = b->bindingType == VK_DEVICE_ADDRESS_BINDING_TYPE_UNBIND_EXT;
    e->frame = vk_frame_now();
    e->type = data && data->objectCount ? (int32_t)data->pObjects[0].objectType : 0;
    e->handle = data && data->objectCount ? data->pObjects[0].objectHandle : 0;
    snprintf(e->name, sizeof(e->name), "%s", data && data->objectCount && data->pObjects[0].pObjectName ? data->pObjects[0].pObjectName : "");
    __atomic_store_n(&e->ok, 1, __ATOMIC_RELEASE);
}

static const char *object_kind(int32_t type) {
    switch (type) {
    case VK_OBJECT_TYPE_DEVICE_MEMORY: return "memory";
    case VK_OBJECT_TYPE_BUFFER: return "buffer";
    case VK_OBJECT_TYPE_IMAGE: return "image";
    case VK_OBJECT_TYPE_DEVICE: return "the device";
    case VK_OBJECT_TYPE_QUEUE: return "the queue";
    case VK_OBJECT_TYPE_COMMAND_BUFFER: return "a command buffer";
    case VK_OBJECT_TYPE_COMMAND_POOL: return "a command pool";
    case VK_OBJECT_TYPE_DESCRIPTOR_POOL: return "a descriptor pool";
    case VK_OBJECT_TYPE_DESCRIPTOR_SET: return "a descriptor set";
    case VK_OBJECT_TYPE_QUERY_POOL: return "a query pool";
    case VK_OBJECT_TYPE_PIPELINE: return "a pipeline";
    case VK_OBJECT_TYPE_SWAPCHAIN_KHR: return "the swapchain";
    case VK_OBJECT_TYPE_UNKNOWN: return "the driver's own";
    default: return "an object";
    }
}

void vk_core_name(VkObjectType type, uint64_t handle, const char *fmt, ...) {
    VkDebugUtilsObjectNameInfoEXT ni;
    char name[48];
    va_list ap;
    if (!VC.addr_report || !vk_set_name || !VC.device || !handle) return;
    va_start(ap, fmt);
    vsnprintf(name, sizeof(name), fmt, ap);
    va_end(ap);
    memset(&ni, 0, sizeof(ni));
    ni.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT;
    ni.objectType = type;
    ni.objectHandle = handle;
    ni.pObjectName = name;
    vk_set_name(VC.device, &ni);
}

/* A report's name: the one the object had, else the swapchain's picture it is (the driver binds them when the
   swapchain is made, before they can be named). */
static const char *addr_name(const AddrEvent *e) {
    static char buf[48];
    uint32_t i;
    if (e->name[0] || e->type != VK_OBJECT_TYPE_IMAGE) return e->name;
    for (i = 0; i < VC.image_count && i < VK_IMAGES_MAX; i++) {
        if ((uint64_t)(uintptr_t)VC.images[i] != e->handle) continue;
        snprintf(buf, sizeof(buf), "the swapchain's picture %u", i);
        return buf;
    }
    return e->name;
}

/* One report to the log: what and when, the object and its name. */
static void addr_log_event(uint64_t addr, const char *lead, const AddrEvent *e) {
    pc_log("vulkan: address 0x%llx: %s%s 0x%llx..0x%llx (%llu KiB) at frame %u: %s 0x%llx \"%s\"", (unsigned long long)addr, lead,
           e->unbind ? "let go of" : "bound", (unsigned long long)e->base, (unsigned long long)(e->base + e->size), (unsigned long long)(e->size >> 10),
           e->frame, object_kind(e->type), (unsigned long long)e->handle, addr_name(e));
}

/* The ranges bound now (bound and not let go of since, in the kept reports) into live (ADDR_RING of room): their count. */
static int addr_live(AddrEvent *live) {
    uint64_t n, k, from;
    int nlive = 0, i, j;
    n = __atomic_load_n(&g_addr_n, __ATOMIC_ACQUIRE);
    from = n > ADDR_RING ? n - ADDR_RING : 0;
    for (k = from; k < n; k++) {
        const AddrEvent *e = &g_addr[k % ADDR_RING];
        if (!__atomic_load_n(&e->ok, __ATOMIC_ACQUIRE)) continue;
        if (!e->unbind) {
            if (nlive < ADDR_RING) live[nlive++] = *e;
            continue;
        }
        for (i = nlive - 1; i >= 0; i--) {
            if (live[i].base == e->base && live[i].handle == e->handle) {
                for (j = i; j + 1 < nlive; j++) live[j] = live[j + 1];
                nlive--;
                break;
            }
        }
    }
    return nlive;
}

/* Whether the kept reports have a memory with e's range: e (an image, a buffer) is then reported with its memory's
   whole range, and the offset in that memory names what is there (vk_frame_addr_owner). */
static int addr_whole_memory(const AddrEvent *e) {
    static uint64_t base, size;
    static int result;
    uint64_t n, k, from;
    if (e->base == base && e->size == size) return result;
    base = e->base;
    size = e->size;
    result = 0;
    n = __atomic_load_n(&g_addr_n, __ATOMIC_ACQUIRE);
    from = n > ADDR_RING ? n - ADDR_RING : 0;
    for (k = from; k < n && !result; k++) {
        const AddrEvent *m = &g_addr[k % ADDR_RING];
        result = m->type == VK_OBJECT_TYPE_DEVICE_MEMORY && m->base == base && m->size == size;
    }
    return result;
}

/* What held addr (the range of prec bytes from it: the fault's precision), newest first: the memory whose range holds
   it (when still bound, the port's object at that offset),
   the objects of their own range that held it (6 at most: a depth's image, the swapchain's pictures, which the driver
   maps apart from their memory), the images and buffers reported with their memory's whole range counted only; then the
   nearest ranges bound now below and above it (an access past the end of one). */
void vk_core_addr_report(uint64_t addr, uint64_t prec, const char *what) {
    uint64_t n, k, from;
    int shown = 0, whole = 0, memory_shown = 0, nlive, i, below = -1, above = -1, held = 0, offsets = 0;
    AddrEvent *live;
    if (!g_addr) {
        if (VC.checkpoints)
            pc_log("vulkan: address 0x%llx (%s): no report of the driver's bindings (VK_EXT_device_address_binding_report missing)",
                   (unsigned long long)addr, what);
        return;
    }
    if (!prec) prec = 1;
    n = __atomic_load_n(&g_addr_n, __ATOMIC_ACQUIRE);
    from = n > ADDR_RING ? n - ADDR_RING : 0;
    pc_log("vulkan: address 0x%llx (%s): the driver's last %llu reports of its bindings searched (of %llu, the frame now %u)",
           (unsigned long long)addr, what, (unsigned long long)(n - from), (unsigned long long)n, vk_frame_now());
    for (k = n; k > from; k--) {
        const AddrEvent *e = &g_addr[(k - 1) % ADDR_RING];
        if (!__atomic_load_n(&e->ok, __ATOMIC_ACQUIRE) || e->base >= addr + prec || addr >= e->base + e->size) continue;
        if (e->type == VK_OBJECT_TYPE_DEVICE_MEMORY) {
            if (memory_shown) continue;
            memory_shown = 1;
            addr_log_event(addr, "its memory ", e);
            if (!e->unbind) {
                char owner[200];
                uint64_t at = addr > e->base ? addr - e->base : 0;
                owner[0] = 0;
                vk_frame_addr_owner((VkDeviceMemory)(uintptr_t)e->handle, (VkDeviceSize)at, owner, sizeof(owner));
                pc_log("vulkan: address 0x%llx: at offset 0x%llx of that memory: %s", (unsigned long long)addr, (unsigned long long)at,
                       owner[0] ? owner : "nothing of the port's now (a free range)");
            }
            continue;
        }
        if (addr_whole_memory(e)) {
            whole++;
            continue;
        }
        if (shown < 6) addr_log_event(addr, "of its own range, ", e);
        shown++;
    }
    if (whole)
        pc_log("vulkan: address 0x%llx: %d reports of images or buffers with their memory's whole range (the offset above names the one there)",
               (unsigned long long)addr, whole);
    if (shown > 6) pc_log("vulkan: address 0x%llx: %d older reports of their own range not shown", (unsigned long long)addr, shown - 6);
    if (!shown && !memory_shown && !whole)
        pc_log("vulkan: address 0x%llx: no range of the driver's reports held it (in the ones kept)", (unsigned long long)addr);
    live = calloc(ADDR_RING, sizeof(AddrEvent));
    if (!live) return;
    nlive = addr_live(live);
    for (i = 0; i < nlive; i++) {
        if (live[i].base < addr + prec && addr < live[i].base + live[i].size) held = 1;
        if (live[i].base + live[i].size <= addr && (below < 0 || live[i].base + live[i].size > live[below].base + live[below].size)) below = i;
        if (live[i].base >= addr + prec && (above < 0 || live[i].base < live[above].base)) above = i;
    }
    if (below >= 0)
        pc_log("vulkan: address 0x%llx: the nearest range bound below ends %llu KiB before it: 0x%llx..0x%llx since frame %u, %s 0x%llx \"%s\"",
               (unsigned long long)addr, (unsigned long long)((addr - (live[below].base + live[below].size)) >> 10), (unsigned long long)live[below].base,
               (unsigned long long)(live[below].base + live[below].size), live[below].frame, object_kind(live[below].type),
               (unsigned long long)live[below].handle, addr_name(&live[below]));
    if (above >= 0)
        pc_log("vulkan: address 0x%llx: the nearest range bound above starts %llu KiB after it: 0x%llx..0x%llx since frame %u, %s 0x%llx \"%s\"",
               (unsigned long long)addr, (unsigned long long)((live[above].base - addr) >> 10), (unsigned long long)live[above].base,
               (unsigned long long)(live[above].base + live[above].size), live[above].frame, object_kind(live[above].type),
               (unsigned long long)live[above].handle, addr_name(&live[above]));
    /* Held by nothing bound: an address worked out from a base of 0 (a view or an attachment without its address)
       would be an offset into an object at least that large; the images of their own range that are (8 at most). */
    for (i = 0; i < nlive && !held && offsets < 8; i++) {
        if (live[i].type != VK_OBJECT_TYPE_IMAGE || addr >= live[i].size || addr_whole_memory(&live[i])) continue;
        pc_log("vulkan: address 0x%llx: as an offset from a base of 0, %.1f %% into %s 0x%llx \"%s\" (%llu KiB, bound at 0x%llx)", (unsigned long long)addr,
               100.0 * (double)addr / (double)live[i].size, object_kind(live[i].type), (unsigned long long)live[i].handle, addr_name(&live[i]),
               (unsigned long long)(live[i].size >> 10), (unsigned long long)live[i].base);
        offsets++;
    }
    free(live);
}

static int addr_cmp(const void *a, const void *b) {
    const AddrEvent *x = a, *y = b;
    return x->base < y->base ? -1 : x->base > y->base;
}

/* The ranges bound now, lowest first, to the log (the test command "gpuaddr 0"). */
void vk_core_addr_list(void) {
    AddrEvent *live;
    int nlive, i;
    if (!g_addr) return;
    live = calloc(ADDR_RING, sizeof(AddrEvent));
    if (!live) return;
    nlive = addr_live(live);
    qsort(live, (size_t)nlive, sizeof(AddrEvent), addr_cmp);
    pc_log("vulkan: GPU address ranges bound now: %d (of %llu reports)", nlive, (unsigned long long)__atomic_load_n(&g_addr_n, __ATOMIC_ACQUIRE));
    for (i = 0; i < nlive; i++)
        pc_log("vulkan: range 0x%llx..0x%llx (%llu KiB) since frame %u: %s 0x%llx \"%s\"", (unsigned long long)live[i].base,
               (unsigned long long)(live[i].base + live[i].size), (unsigned long long)(live[i].size >> 10), live[i].frame, object_kind(live[i].type),
               (unsigned long long)live[i].handle, addr_name(&live[i]));
    free(live);
}

static VKAPI_ATTR VkBool32 VKAPI_CALL on_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types,
                                                 const VkDebugUtilsMessengerCallbackDataEXT *data, void *user) {
    (void)user;
    if (types & VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT) {
        const VkBaseInStructure *s = data ? (const VkBaseInStructure *)data->pNext : 0;
        while (s && s->sType != VK_STRUCTURE_TYPE_DEVICE_ADDRESS_BINDING_CALLBACK_DATA_EXT) s = s->pNext;
        if (s) addr_record((const VkDeviceAddressBindingCallbackDataEXT *)s, data);
        return VK_FALSE;
    }
    /* (the information and verbose messages the address report asks for: not the program's) */
    if (!(severity & (VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT))) return VK_FALSE;
    if (!(types & (VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT))) {
        /* The loader's own messages (a layer of another program installed on the machine that fails to load, such as
           ReShade's): written, not counted against the program. */
        pc_log("vulkan loader: %s", data && data->pMessage ? data->pMessage : "?");
        return VK_FALSE;
    }
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        VC.errors++;
        if (VC.errors <= 200) pc_log("vulkan validation error: %s", data && data->pMessage ? data->pMessage : "?");
    } else if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        VC.warnings++;
        if (VC.warnings <= 200) pc_log("vulkan validation warning: %s", data && data->pMessage ? data->pMessage : "?");
    }
    return VK_FALSE;
}

static int has_layer(const char *name) {
    uint32_t n = 0, i;
    VkLayerProperties *p;
    int found = 0;
    if (vkEnumerateInstanceLayerProperties(&n, 0) != VK_SUCCESS || !n) return 0;
    p = calloc(n, sizeof(*p));
    if (p && vkEnumerateInstanceLayerProperties(&n, p) == VK_SUCCESS) {
        for (i = 0; i < n && !found; i++) found = strcmp(p[i].layerName, name) == 0;
    }
    free(p);
    return found;
}

static int layer_has_extension(const char *layer, const char *name) {
    uint32_t n = 0, i;
    VkExtensionProperties *p;
    int found = 0;
    if (vkEnumerateInstanceExtensionProperties(layer, &n, 0) != VK_SUCCESS || !n) return 0;
    p = calloc(n, sizeof(*p));
    if (p && vkEnumerateInstanceExtensionProperties(layer, &n, p) == VK_SUCCESS) {
        for (i = 0; i < n && !found; i++) found = strcmp(p[i].extensionName, name) == 0;
    }
    free(p);
    return found;
}

static int make_instance(int validation) {
    uint32_t sdl_n = 0, n = 0, version = VK_API_VERSION_1_0;
    const char *const *sdl_ext = SDL_Vulkan_GetInstanceExtensions(&sdl_n);
    const char *ext[16], *layers[1];
    uint32_t layer_n = 0;
    VkApplicationInfo app;
    VkInstanceCreateInfo ci;
    VkDebugUtilsMessengerCreateInfoEXT dm;
    VkValidationFeaturesEXT vf;
    /* Validation=1: the synchronisation checks (barriers, semaphores, hazards between the passes); Validation=2: the
       GPU-assisted checks instead (the shaders' reads through the bindless table and the buffer addresses checked on
       the GPU itself: a descriptor never written or out of the table, an address outside its buffer). */
    VkValidationFeatureEnableEXT vf_on[1] = {validation >= 2 ? VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT
                                                             : VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT};
    int sync_validation = 0;
    VkResult r;
    if (!sdl_ext) {
        pc_log("vulkan: SDL gives no instance extensions (%s)", SDL_GetError());
        return 0;
    }
    for (n = 0; n < sdl_n && n < 12; n++) ext[n] = sdl_ext[n];
    /* What VK_EXT_full_screen_exclusive asks of the instance (the exclusive full screen of the options). */
    if (pc_window_exclusive() && layer_has_extension(0, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME)) {
        ext[n++] = VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME;
        VC.fse = 1;
    }
    if (validation) {
        if (has_layer("VK_LAYER_KHRONOS_validation")) {
            layers[layer_n++] = "VK_LAYER_KHRONOS_validation";
            ext[n++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
            /* The synchronisation checks too (barriers, semaphores, hazards between the passes). */
            if (layer_has_extension("VK_LAYER_KHRONOS_validation", VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME)) {
                ext[n++] = VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME;
                sync_validation = 1;
            }
        } else {
            pc_log("vulkan: validation asked, but VK_LAYER_KHRONOS_validation is not installed (Vulkan SDK)");
            validation = 0;
        }
    }
    /* The diagnostic option Checkpoints: a messenger of its own (with or without the validation layer) for the driver's
       report of the GPU addresses it binds (the device's VK_EXT_device_address_binding_report, make_device). */
    VC.messenger_for_report = 0;
    if (pc_setting_int("Checkpoints", 0)) {
        if (validation) VC.messenger_for_report = 1;
        else if (layer_has_extension(0, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            ext[n++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
            VC.messenger_for_report = 1;
        }
    }
    if (vkEnumerateInstanceVersion) vkEnumerateInstanceVersion(&version);
    if (version < VK_API_VERSION_1_3) {
        pc_log("vulkan: the loader gives Vulkan %u.%u, 1.3 is needed", VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version));
        return 0;
    }
    memset(&app, 0, sizeof(app));
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "rFactor (Open-rFactor PC)";
    app.applicationVersion = 1;
    app.pEngineName = "Open-rFactor";
    app.engineVersion = 1;
    app.apiVersion = VK_API_VERSION_1_3;
    memset(&dm, 0, sizeof(dm));
    dm.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    dm.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    dm.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    dm.pfnUserCallback = on_message;
    memset(&vf, 0, sizeof(vf));
    vf.sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT;
    vf.pNext = &dm;
    vf.enabledValidationFeatureCount = 1;
    vf.pEnabledValidationFeatures = vf_on;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pNext = !validation ? 0 : sync_validation ? (const void *)&vf : (const void *)&dm;
    ci.pApplicationInfo = &app;
    ci.enabledLayerCount = layer_n;
    ci.ppEnabledLayerNames = layers;
    ci.enabledExtensionCount = n;
    ci.ppEnabledExtensionNames = ext;
    r = vkCreateInstance(&ci, 0, &VC.instance);
    if (r != VK_SUCCESS) {
        pc_log("vulkan: vkCreateInstance failed (%s)", vk_result_name(r));
        return 0;
    }
#define LOAD(f) f = (PFN_##f)vkGetInstanceProcAddr(VC.instance, #f);
    VK_INSTANCE(LOAD)
#undef LOAD
    if (validation && vkCreateDebugUtilsMessengerEXT) vkCreateDebugUtilsMessengerEXT(VC.instance, &dm, 0, &VC.messenger);
    /* the address reports' messenger, made after the layer's (which would say what it refuses of it), for their type
       alone and every severity (the reports come as information) */
    if (VC.messenger_for_report && vkCreateDebugUtilsMessengerEXT) {
        VkDebugUtilsMessengerCreateInfoEXT da = dm;
        da.pNext = 0;
        da.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        da.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT;
        vkCreateDebugUtilsMessengerEXT(VC.instance, &da, 0, &VC.messenger_addr);
    }
    if (!VC.messenger_addr) VC.messenger_for_report = 0;
    vk_set_name = VC.messenger_for_report ? (PFN_vkSetDebugUtilsObjectNameEXT)vkGetInstanceProcAddr(VC.instance, "vkSetDebugUtilsObjectNameEXT") : 0;
    if (validation)
        pc_log("vulkan: Khronos validation layer on%s", !sync_validation ? "" : validation >= 2 ? ", with the GPU-assisted checks" : ", with the synchronisation checks");
    VC.validation = validation;
    return 1;
}

static int device_has(VkPhysicalDevice gpu, const char *name) {
    uint32_t n = 0, i;
    VkExtensionProperties *p;
    int found = 0;
    if (vkEnumerateDeviceExtensionProperties(gpu, 0, &n, 0) != VK_SUCCESS || !n) return 0;
    p = calloc(n, sizeof(*p));
    if (p && vkEnumerateDeviceExtensionProperties(gpu, 0, &n, p) == VK_SUCCESS) {
        for (i = 0; i < n && !found; i++) found = strcmp(p[i].extensionName, name) == 0;
    }
    free(p);
    return found;
}

/* The GPU: a discrete one first, then an integrated one, then any; Vulkan 1.3, drawing and showing on the window. */
static int pick_gpu(void) {
    uint32_t n = 0, i, best_score = 0;
    VkPhysicalDevice *all;
    if (vkEnumeratePhysicalDevices(VC.instance, &n, 0) != VK_SUCCESS || !n) {
        pc_log("vulkan: no GPU");
        return 0;
    }
    all = calloc(n, sizeof(*all));
    if (!all || vkEnumeratePhysicalDevices(VC.instance, &n, all) != VK_SUCCESS) {
        free(all);
        return 0;
    }
    for (i = 0; i < n; i++) {
        VkPhysicalDeviceProperties props;
        VkQueueFamilyProperties fam[32];
        uint32_t nf = 32, f, score;
        vkGetPhysicalDeviceProperties(all[i], &props);
        if (props.apiVersion < VK_API_VERSION_1_3 || !device_has(all[i], VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
        vkGetPhysicalDeviceQueueFamilyProperties(all[i], &nf, fam);
        for (f = 0; f < nf; f++) {
            VkBool32 present = VK_FALSE;
            if (!(fam[f].queueFlags & VK_QUEUE_GRAPHICS_BIT) || !fam[f].timestampValidBits) continue;
            vkGetPhysicalDeviceSurfaceSupportKHR(all[i], f, VC.surface, &present);
            if (present) break;
        }
        if (f == nf) continue;
        score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
        if (score > best_score) {
            best_score = score;
            VC.gpu = all[i];
            VC.family = f;
            VC.props = props;
            SDL_snprintf(VC.device_name, sizeof(VC.device_name), "%s", props.deviceName);
            VC.api = props.apiVersion;
        }
    }
    free(all);
    if (!VC.gpu) pc_log("vulkan: no GPU with Vulkan 1.3 can draw on the window");
    return VC.gpu != 0;
}

static int format_ok(VkFormat f, VkFormatFeatureFlags want) {
    VkFormatProperties p;
    vkGetPhysicalDeviceFormatProperties(VC.gpu, f, &p);
    return (p.optimalTilingFeatures & want) == want;
}

int vk_depth_has_stencil(void) {
    return VC.depth_format == VK_FORMAT_D24_UNORM_S8_UINT;
}

/* The sample counts an image of this format and use can have (VkImageFormatProperties). */
static unsigned image_samples(VkFormat f, VkImageUsageFlags usage) {
    VkImageFormatProperties p;
    if (vkGetPhysicalDeviceImageFormatProperties(VC.gpu, f, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &p) != VK_SUCCESS) return 1u;
    return (unsigned)p.sampleCounts;
}

/* FSAA (Config.ini) as the screen's samples (spec_pc_video 1.5, 7.2): 2, 3, 4, 6, 16 as they are, the game's masked
   types; 3 and 6 have no such count in Vulkan (powers of two only): none, as the game when the card did not announce
   the type (spec_finitions_pc 3.2); 32 to 36, the driver's non-maskable qualities 0 to 4, to 2, 4, 8, 8, 16 (the port's
   choice: their meaning was the driver's); 0, 1, 5, 7 to 15, 37 and more: none, as the game (it had no mode for them).
   A count the GPU lacks: none, as the game when the card refused the mode. */
static int fsaa_samples(int fsaa) {
    switch (fsaa) {
    case 2: return 2;
    case 3: return 3;
    case 4: return 4;
    case 6: return 6;
    case 16: return 16;
    case 32: return 2;
    case 33: return 4;
    case 34: return 8;
    case 35: return 8;
    case 36: return 16;
    default: return 1;
    }
}

static void choose_samples(int fsaa) {
    int want = fsaa_samples(fsaa), k;
    char have[64];
    size_t n = 0;
    VC.fsaa = fsaa;
    VC.sample_counts = image_samples(VK_FORMAT_R8G8B8A8_UNORM,
                                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) &
                       image_samples(VC.depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) &
                       (unsigned)VC.props.limits.framebufferColorSampleCounts & (unsigned)VC.props.limits.framebufferDepthSampleCounts;
    have[0] = 0;
    for (k = 1; k <= 64; k *= 2) {
        if (VC.sample_counts & (unsigned)k) n += (size_t)snprintf(have + n, n < sizeof(have) ? sizeof(have) - n : 0, "%s%d", n ? " " : "", k);
    }
    VC.samples = want > 1 && (want & (want - 1)) == 0 && (VC.sample_counts & (unsigned)want) ? want : 1;
    if (want <= 1) pc_log("vulkan: FSAA %d: no anti-aliasing (as the game)", fsaa);
    else if (VC.samples == want) pc_log("vulkan: FSAA %d: the screen multisampled, %d samples (the GPU has %s)", fsaa, want, have);
    else pc_log("vulkan: FSAA %d: %d samples asked, the GPU has %s: no anti-aliasing (as the game when the card refused)", fsaa, want, have);
}

static int make_device(void) {
    float prio = 1.0f;
    const char *ext[12];
    uint32_t next = 0;
    VkDeviceQueueCreateInfo q;
    VkDeviceCreateInfo ci;
    VkPhysicalDeviceFeatures2 have, want;
    VkPhysicalDeviceVulkan12Features have12, want12;
    VkPhysicalDeviceVulkan13Features have13, want13;
    VkPhysicalDeviceFaultFeaturesEXT have_fault, want_fault;
    VkPhysicalDeviceRobustness2FeaturesEXT have_r2, want_r2;
    VkPhysicalDeviceAddressBindingReportFeaturesEXT have_ab, want_ab;
    int robust = pc_setting_int("Robustness", 0) & 7, has_r2 = 0;
    VkResult r;
    VC.fault = VC.host_import = VC.checkpoints = VC.robust = VC.addr_report = 0;
    memset(&have_ab, 0, sizeof(have_ab));
    have_ab.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT;
    memset(&want_ab, 0, sizeof(want_ab));
    want_ab.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT;
    memset(&have_r2, 0, sizeof(have_r2));
    have_r2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT;
    VC.host_align = 0;
    memset(&have_fault, 0, sizeof(have_fault));
    have_fault.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT;
    memset(&have13, 0, sizeof(have13));
    have13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    memset(&have12, 0, sizeof(have12));
    have12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    have12.pNext = &have13;
    memset(&have, 0, sizeof(have));
    have.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    have.pNext = &have12;
    if (robust && device_has(VC.gpu, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME)) {
        has_r2 = 1;
        have_fault.pNext = &have_r2;
    }
    if (device_has(VC.gpu, VK_EXT_DEVICE_FAULT_EXTENSION_NAME)) have13.pNext = &have_fault;
    else if (has_r2) have13.pNext = &have_r2;
    /* (the address report's feature, asked first in the chain) */
    if (VC.messenger_for_report && device_has(VC.gpu, VK_EXT_DEVICE_ADDRESS_BINDING_REPORT_EXTENSION_NAME)) {
        have_ab.pNext = have.pNext;
        have.pNext = &have_ab;
    }
    vkGetPhysicalDeviceFeatures2(VC.gpu, &have);
    if (!have.features.textureCompressionBC || !have.features.samplerAnisotropy || !have12.bufferDeviceAddress ||
        !have12.descriptorIndexing || !have12.runtimeDescriptorArray || !have12.descriptorBindingPartiallyBound ||
        !have12.descriptorBindingSampledImageUpdateAfterBind || !have12.descriptorBindingUpdateUnusedWhilePending ||
        !have13.dynamicRendering || !have13.synchronization2) {
        pc_log("vulkan: the GPU lacks a feature the renderer needs (BC textures, anisotropy, buffer addresses, descriptor indexing, "
               "dynamic rendering, synchronization2)");
        return 0;
    }
    memset(&want13, 0, sizeof(want13));
    want13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    want13.dynamicRendering = VK_TRUE;
    want13.synchronization2 = VK_TRUE;
    /* discard in SPIR-V 1.6 (required by Vulkan 1.3) */
    want13.shaderDemoteToHelperInvocation = have13.shaderDemoteToHelperInvocation;
    memset(&want12, 0, sizeof(want12));
    want12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    want12.pNext = &want13;
    want12.bufferDeviceAddress = VK_TRUE;
    want12.descriptorIndexing = VK_TRUE;
    want12.runtimeDescriptorArray = VK_TRUE;
    want12.descriptorBindingPartiallyBound = VK_TRUE;
    want12.descriptorBindingSampledImageUpdateAfterBind = VK_TRUE;
    want12.descriptorBindingUpdateUnusedWhilePending = VK_TRUE;
    want12.scalarBlockLayout = have12.scalarBlockLayout;
    memset(&want, 0, sizeof(want));
    want.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    want.pNext = &want12;
    want.features.textureCompressionBC = VK_TRUE;
    want.features.samplerAnisotropy = VK_TRUE;
    want.features.shaderInt64 = have.features.shaderInt64;
    /* The sun's cascades keep their casters toward the sun (game/gfx.h gfx_sun_cascade_begin). */
    want.features.depthClamp = have.features.depthClamp;
    VC.depth_clamp = have.features.depthClamp != 0;
    /* The wet look's probe (vk_frame.c WETP: the "wet:" lines of log.txt): its pixels keep the nearest fragment's
       depth by an atomic minimum and its counts by a store, in a buffer the pixel programs write. */
    VC.frag_atomics = have.features.fragmentStoresAndAtomics != 0;
    want.features.fragmentStoresAndAtomics = have.features.fragmentStoresAndAtomics;
    ext[next++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    if (device_has(VC.gpu, VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)) {
        ext[next++] = VK_EXT_MEMORY_BUDGET_EXTENSION_NAME;
        VC.has_budget = 1;
    }
    /* The exclusive full screen of the options (ExclusiveFullscreen, UseConfigVideoMode with WindowedMode=0) asked of
       the driver itself, as Direct3D 9's exclusive mode of the game: the swapchain application-controlled, the mode
       acquired at each swapchain and again after Alt-Tab (spec_finitions_pc 3). */
    if (VC.fse && device_has(VC.gpu, VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME)) ext[next++] = VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME;
    else VC.fse = 0;
    /* What the driver says of a loss (log.txt), when it can say it. */
    memset(&want_fault, 0, sizeof(want_fault));
    want_fault.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT;
    if (have_fault.deviceFault) {
        ext[next++] = VK_EXT_DEVICE_FAULT_EXTENSION_NAME;
        want_fault.deviceFault = VK_TRUE;
        want13.pNext = &want_fault;
        VC.fault = 1;
    }
    /* The blocks the CPU writes in the program's own memory, imported: their addresses, which the common code keeps,
       outlive a device made again after a loss (vk_mem.c). */
    if (device_has(VC.gpu, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME)) {
        VkPhysicalDeviceProperties2 p2;
        VkPhysicalDeviceExternalMemoryHostPropertiesEXT hp;
        memset(&hp, 0, sizeof(hp));
        hp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT;
        memset(&p2, 0, sizeof(p2));
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &hp;
        vkGetPhysicalDeviceProperties2(VC.gpu, &p2);
        if (hp.minImportedHostPointerAlignment && hp.minImportedHostPointerAlignment <= (64u << 10)) {
            ext[next++] = VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME;
            VC.host_import = 1;
            VC.host_align = hp.minImportedHostPointerAlignment;
        }
    }
    /* The diagnostic option Checkpoints (rfpc.ini, off: nothing of it is made): a mark before each draw, to name the work
       the GPU was doing when it lost the device (docs/PORTING_PC.md "The crashes of 25 November"). */
    if (pc_setting_int("Checkpoints", 0) && device_has(VC.gpu, VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME)) {
        ext[next++] = VK_NV_DEVICE_DIAGNOSTIC_CHECKPOINTS_EXTENSION_NAME;
        VC.checkpoints = 1;
    }
    /* With Checkpoints too: the driver reports each range of GPU addresses it binds and lets go of (the messenger's
       address journal, vk_core_addr_report), so that a fault's address names what held it. */
    if (VC.messenger_for_report && have_ab.reportAddressBinding) {
        ext[next++] = VK_EXT_DEVICE_ADDRESS_BINDING_REPORT_EXTENSION_NAME;
        want_ab.reportAddressBinding = VK_TRUE;
        want_ab.pNext = want.pNext;
        want.pNext = &want_ab;
        VC.addr_report = 1;
        if (!g_addr) g_addr = calloc(ADDR_RING, sizeof(AddrEvent));
        if (!g_addr) VC.addr_report = 0;
    }
    /* The diagnostic option Robustness (rfpc.ini, 0: off, as the game's Direct3D 9 never asked for it; docs/PORTING_PC.md
       "The losses of 25 November in the evening, and the crash at the next load"): the GPU bounds the accesses it
       covers, so that a loss gone with it names the kind of access (buffers 1: vertices, indices; images 2: a texel
       outside its image; 4: a null descriptor reads zeros). The buffer addresses the programs read (the arena's blocks)
       are not covered. */
    memset(&want_r2, 0, sizeof(want_r2));
    want_r2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT;
    if ((robust & 1) && have.features.robustBufferAccess) {
        want.features.robustBufferAccess = VK_TRUE;
        want_r2.robustBufferAccess2 = have_r2.robustBufferAccess2;
        VC.robust |= 1;
    }
    if ((robust & 2) && (have13.robustImageAccess || have_r2.robustImageAccess2)) {
        want13.robustImageAccess = have13.robustImageAccess;
        want_r2.robustImageAccess2 = have_r2.robustImageAccess2;
        VC.robust |= 2;
    }
    if ((robust & 4) && have_r2.nullDescriptor) {
        want_r2.nullDescriptor = VK_TRUE;
        VC.robust |= 4;
    }
    if (has_r2 && (want_r2.robustBufferAccess2 || want_r2.robustImageAccess2 || want_r2.nullDescriptor)) {
        ext[next++] = VK_EXT_ROBUSTNESS_2_EXTENSION_NAME;
        want_r2.pNext = want13.pNext;
        want13.pNext = &want_r2;
    }
    if (robust)
        pc_log("vulkan: diagnostic option Robustness %d: buffers %s, images %s, null descriptors %s", robust,
               !(VC.robust & 1) ? "off" : want_r2.robustBufferAccess2 ? "bounded (robustBufferAccess2)" : "bounded (robustBufferAccess)",
               !(VC.robust & 2) ? "off" : want_r2.robustImageAccess2 ? "bounded (robustImageAccess2)" : "bounded (robustImageAccess)",
               (VC.robust & 4) ? "allowed (nullDescriptor)" : "off");
    memset(&q, 0, sizeof(q));
    q.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    q.queueFamilyIndex = VC.family;
    q.queueCount = 1;
    q.pQueuePriorities = &prio;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.pNext = &want;
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &q;
    ci.enabledExtensionCount = next;
    ci.ppEnabledExtensionNames = ext;
    r = vkCreateDevice(VC.gpu, &ci, 0, &VC.device);
    if (r != VK_SUCCESS) {
        pc_log("vulkan: vkCreateDevice failed (%s)", vk_result_name(r));
        return 0;
    }
#define LOAD(f) f = (PFN_##f)vkGetDeviceProcAddr(VC.device, #f);
    VK_DEVICE(LOAD)
#undef LOAD
    if (VC.fse) {
        vk_acquire_fse = (PFN_vkAcquireFullScreenExclusiveModeEXT)vkGetDeviceProcAddr(VC.device, "vkAcquireFullScreenExclusiveModeEXT");
        if (!vk_acquire_fse) VC.fse = 0;
    }
    vk_fault_info = VC.fault ? (PFN_vkGetDeviceFaultInfoEXT)vkGetDeviceProcAddr(VC.device, "vkGetDeviceFaultInfoEXT") : 0;
    if (!vk_fault_info) VC.fault = 0;
    vk_host_pointer_properties =
        VC.host_import ? (PFN_vkGetMemoryHostPointerPropertiesEXT)vkGetDeviceProcAddr(VC.device, "vkGetMemoryHostPointerPropertiesEXT") : 0;
    if (!vk_host_pointer_properties) VC.host_import = 0;
    vk_cmd_checkpoint = VC.checkpoints ? (PFN_vkCmdSetCheckpointNV)vkGetDeviceProcAddr(VC.device, "vkCmdSetCheckpointNV") : 0;
    vk_checkpoint_data = VC.checkpoints ? (PFN_vkGetQueueCheckpointDataNV)vkGetDeviceProcAddr(VC.device, "vkGetQueueCheckpointDataNV") : 0;
    if (!vk_cmd_checkpoint || !vk_checkpoint_data) VC.checkpoints = 0;
    vkGetDeviceQueue(VC.device, VC.family, 0, &VC.queue);
    vkGetPhysicalDeviceMemoryProperties(VC.gpu, &VC.memprops);
    /* The depth buffer of the game's Direct3D 9 (D24X8: 24 bits, no stencil, spec_pc_video 1.8), else D24S8 (the same
       depth), else 32-bit float with the same projection (GPUs without D24, AMD's). */
    {
        VkFormatFeatureFlags f = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        if (format_ok(VK_FORMAT_X8_D24_UNORM_PACK32, f)) VC.depth_format = VK_FORMAT_X8_D24_UNORM_PACK32;
        else if (format_ok(VK_FORMAT_D24_UNORM_S8_UINT, f)) VC.depth_format = VK_FORMAT_D24_UNORM_S8_UINT;
        else VC.depth_format = VK_FORMAT_D32_SFLOAT;
    }
    return 1;
}

uint32_t vk_core_memory_type(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags avoid) {
    uint32_t i;
    for (i = 0; i < VC.memprops.memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = VC.memprops.memoryTypes[i].propertyFlags;
        if ((bits & (1u << i)) && (f & want) == want && !(f & avoid)) return i;
    }
    for (i = 0; i < VC.memprops.memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = VC.memprops.memoryTypes[i].propertyFlags;
        if ((bits & (1u << i)) && (f & want) == want) return i;
    }
    return UINT32_MAX;
}

static void drop_swapchain_semaphores(void) {
    uint32_t i;
    for (i = 0; i < VK_IMAGES_MAX; i++) {
        if (VC.rendered[i]) vkDestroySemaphore(VC.device, VC.rendered[i], 0);
        VC.rendered[i] = 0;
    }
}

/* The exclusive mode of an application-controlled swapchain, taken while the window has the focus (the driver refuses
   it otherwise); lost (Alt-Tab, VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT at an acquisition or a presentation), it is
   asked again at the next frame with the focus, as Direct3D 9's device of the game comes back with its window. */
void vk_core_fse_acquire(void) {
    static int logged;
    VkResult r;
    if (!VC.fse_app || VC.fse_held || !VC.swapchain || !(SDL_GetWindowFlags(VC.window) & SDL_WINDOW_INPUT_FOCUS)) return;
    r = vk_acquire_fse(VC.device, VC.swapchain);
    VC.fse_held = r == VK_SUCCESS;
    if (logged < 8) {
        logged++;
        pc_log("vulkan: VK_EXT_full_screen_exclusive: %s (%s)", VC.fse_held ? "the exclusive mode taken" : "the exclusive mode refused", vk_result_name(r));
    }
}

void vk_core_fse_lost(void) {
    if (!VC.fse_held) return;
    VC.fse_held = 0;
    pc_log("vulkan: VK_EXT_full_screen_exclusive: the exclusive mode lost (asked again with the focus)");
}

/* The swapchain at the window's drawable size: 0 when the window has no area (minimised). */
static int make_swapchain(void) {
    VkSurfaceCapabilitiesKHR caps;
    VkSurfaceFormatKHR formats[64];
    VkPresentModeKHR modes[16];
    uint32_t nf = 64, nm = 16, i, count;
    VkSwapchainCreateInfoKHR ci;
    VkSwapchainKHR old = VC.swapchain;
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    VkSemaphoreCreateInfo si;
    int w = 0, h = 0;
    VkResult r;
    SDL_GetWindowSizeInPixels(VC.window, &w, &h);
    if (w <= 0 || h <= 0) return 0;
    r = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VC.gpu, VC.surface, &caps);
    if (r == VK_ERROR_SURFACE_LOST_KHR) {
        /* the window's surface gone (the display's driver): made again at the frame's end (vk_core_surface_remake) */
        VC.surface_lost = 1;
        return 0;
    }
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(VC.gpu, VC.surface, &nf, formats) < 0 || !nf) return 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(VC.gpu, VC.surface, &nm, modes);
    VC.format = formats[0].format;
    for (i = 0; i < nf; i++) {
        /* 8 bits per channel, no sRGB conversion: the game's colours are already the display's. */
        if (formats[i].format == VK_FORMAT_B8G8R8A8_UNORM && formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            VC.format = formats[i].format;
            break;
        }
    }
    /* The game's rule (spec_pc_video 1.6): in full screen VSync=1 waits for the vertical retrace (FIFO) and VSync=0
       presents at once, tearing (IMMEDIATE, else MAILBOX); in a window VSync is not read and the picture goes at once,
       the compositor showing it whole (MAILBOX, else IMMEDIATE). Option Tearing: IMMEDIATE first in a window too. */
    VC.fs_mode = (SDL_GetWindowFlags(VC.window) & SDL_WINDOW_FULLSCREEN) != 0;
    if (!VC.vsync || !VC.fs_mode) {
        int tear = VC.fs_mode || VC.tearing;
        VkPresentModeKHR first = tear ? VK_PRESENT_MODE_IMMEDIATE_KHR : VK_PRESENT_MODE_MAILBOX_KHR;
        VkPresentModeKHR second = tear ? VK_PRESENT_MODE_MAILBOX_KHR : VK_PRESENT_MODE_IMMEDIATE_KHR;
        for (i = 0; i < nm; i++) {
            if (modes[i] == first) mode = modes[i];
        }
        for (i = 0; i < nm && mode == VK_PRESENT_MODE_FIFO_KHR; i++) {
            if (modes[i] == second) mode = modes[i];
        }
    }
    if (caps.currentExtent.width != 0xFFFFFFFFu) {
        VC.extent = caps.currentExtent;
    } else {
        VC.extent.width = (uint32_t)w;
        VC.extent.height = (uint32_t)h;
    }
    if (!VC.extent.width || !VC.extent.height) return 0;
    count = caps.minImageCount + 1;
    if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;
    if (count > VK_IMAGES_MAX) count = VK_IMAGES_MAX;
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        pc_log("vulkan: the swapchain's pictures cannot be written by a transfer on this GPU");
        return 0;
    }
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = VC.surface;
    ci.minImageCount = count;
    ci.imageFormat = VC.format;
    ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent = VC.extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = old;
    /* The exclusive full screen (VC.fse): while the window is in full screen, the swapchain's exclusive mode is the
       program's to take (application-controlled) on the window's monitor; a window keeps the driver's default. */
    VC.fse_app = VC.fse && (SDL_GetWindowFlags(VC.window) & SDL_WINDOW_FULLSCREEN);
    VC.fse_held = 0;
    {
        VkSurfaceFullScreenExclusiveInfoEXT fs;
        VkSurfaceFullScreenExclusiveWin32InfoEXT fw;
        if (VC.fse_app) {
            HWND hwnd = (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(VC.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, 0);
            memset(&fw, 0, sizeof(fw));
            fw.sType = VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_WIN32_INFO_EXT;
            fw.hmonitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
            memset(&fs, 0, sizeof(fs));
            fs.sType = VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT;
            fs.pNext = &fw;
            fs.fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_APPLICATION_CONTROLLED_EXT;
            ci.pNext = &fs;
        }
        r = vkCreateSwapchainKHR(VC.device, &ci, 0, &VC.swapchain);
    }
    if (old) vkDestroySwapchainKHR(VC.device, old, 0);
    if (r != VK_SUCCESS) {
        VC.swapchain = 0;
        pc_log("vulkan: vkCreateSwapchainKHR failed (%s)", vk_result_name(r));
        if (r == VK_ERROR_SURFACE_LOST_KHR) VC.surface_lost = 1;
        vk_core_lost(r, "the swapchain's making", 0);
        return 0;
    }
    vk_core_fse_acquire();
    VC.image_count = VK_IMAGES_MAX;
    vkGetSwapchainImagesKHR(VC.device, VC.swapchain, &VC.image_count, VC.images);
    for (i = 0; i < VC.image_count; i++) vk_core_name(VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)VC.images[i], "the swapchain's picture %u", i);
    drop_swapchain_semaphores();
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (i = 0; i < VC.image_count; i++) vkCreateSemaphore(VC.device, &si, 0, &VC.rendered[i]);
    VC.present_fifo = mode == VK_PRESENT_MODE_FIFO_KHR;
    pc_log("vulkan: swapchain %ux%u, %u pictures, format %d, present mode %s (VSync %d%s%s)", VC.extent.width, VC.extent.height, VC.image_count,
           (int)VC.format, mode == VK_PRESENT_MODE_FIFO_KHR ? "FIFO (vertical sync)" : mode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX" : "IMMEDIATE",
           VC.vsync, VC.fs_mode ? ", full screen" : ", a window: VSync not read, as the game", VC.tearing ? ", option Tearing" : "");
    VC.stale = 0;
    return 1;
}

int vk_core_swapchain_ready(void) {
    /* Full screen and window present differently (make_swapchain): a change of the window's kind makes it again. */
    if (VC.swapchain && VC.fs_mode != ((SDL_GetWindowFlags(VC.window) & SDL_WINDOW_FULLSCREEN) != 0)) VC.stale = 1;
    if (VC.stale || !VC.swapchain) {
        vkDeviceWaitIdle(VC.device);
        if (!make_swapchain()) return 0;
    }
    vk_core_fse_acquire();
    return 1;
}

/* What vk_core_init was asked, for a device made again. */
static int g_validation_asked;

/* Instance, surface, GPU, device, samples, swapchain (vk_core_init, and again after a loss: vk_core_remake). */
static int core_make(int validation, int fsaa) {
    uint64_t t0 = SDL_GetTicksNS(), t1, t2, t3, t4;
    if (!make_instance(validation)) return 0;
    t1 = SDL_GetTicksNS();
    if (!SDL_Vulkan_CreateSurface(VC.window, VC.instance, 0, &VC.surface)) {
        pc_log("vulkan: no surface for the window (%s)", SDL_GetError());
        VC.surface = 0;
        return 0;
    }
    t2 = SDL_GetTicksNS();
    if (!pick_gpu()) return 0;
    t3 = SDL_GetTicksNS();
    if (!make_device()) return 0;
    t4 = SDL_GetTicksNS();
    pc_log("vulkan: made in %.1f ms: instance %.1f, surface %.1f, GPU chosen %.1f, device %.1f", (double)(t4 - t0) / 1e6, (double)(t1 - t0) / 1e6,
           (double)(t2 - t1) / 1e6, (double)(t3 - t2) / 1e6, (double)(t4 - t3) / 1e6);
    pc_log("vulkan: %s, Vulkan %u.%u.%u, queue family %u, depth %s%s%s%s%s%s", VC.device_name, VK_API_VERSION_MAJOR(VC.api), VK_API_VERSION_MINOR(VC.api),
           VK_API_VERSION_PATCH(VC.api), VC.family,
           VC.depth_format == VK_FORMAT_X8_D24_UNORM_PACK32 ? "D24X8 (as the game)"
           : VC.depth_format == VK_FORMAT_D24_UNORM_S8_UINT ? "D24S8 (24 bits, as the game)"
                                                             : "D32 float (no 24-bit depth on this GPU)",
           VC.validation ? ", validation layer on" : "", VC.fault ? ", device faults reported" : "",
           VC.host_import ? ", CPU-written blocks in the program's memory (kept through a loss)" : "",
           VC.checkpoints ? (VC.addr_report ? ", a checkpoint before each draw and the GPU addresses bound reported (diagnostic option Checkpoints)"
                                            : ", a checkpoint before each draw (diagnostic option Checkpoints)")
                          : "",
           VC.robust ? ", the GPU's accesses bounded (diagnostic option Robustness)" : "");
    choose_samples(fsaa);
    make_swapchain();
    return 1;
}

int vk_core_init(struct SDL_Window *window, int validation, int vsync, int tearing, int fsaa) {
    memset(&VC, 0, sizeof(VC));
    VC.window = window;
    VC.vsync = vsync;
    VC.tearing = tearing;
    g_validation_asked = validation;
    vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)SDL_Vulkan_GetVkGetInstanceProcAddr();
    if (!vkGetInstanceProcAddr) {
        pc_log("vulkan: no Vulkan loader (%s)", SDL_GetError());
        return 0;
    }
#define LOAD(f) f = (PFN_##f)vkGetInstanceProcAddr(0, #f);
    VK_GLOBAL(LOAD)
#undef LOAD
    return core_make(validation, fsaa);
}

/* The device's part of what vk_core_init made, let go of: the swapchain and the device (the instance, the surface, the
   messenger and the GPU's handle stay). */
static void device_part_drop(void) {
    if (VC.device) {
        /* on a lost device it returns at once (VK_ERROR_DEVICE_LOST): nothing is waited for */
        vkDeviceWaitIdle(VC.device);
        drop_swapchain_semaphores();
        if (VC.swapchain) vkDestroySwapchainKHR(VC.device, VC.swapchain, 0);
        vkDestroyDevice(VC.device, 0);
    }
    VC.swapchain = 0;
    VC.image_count = 0;
    memset(VC.images, 0, sizeof(VC.images));
    VC.device = 0;
    VC.queue = 0;
    VC.fse_app = VC.fse_held = 0;
    vk_acquire_fse = 0;
    vk_fault_info = 0;
    vk_host_pointer_properties = 0;
    vk_cmd_checkpoint = 0;
    vk_checkpoint_data = 0;
}

/* The rest: the surface, the messenger, the instance. */
static void instance_part_drop(void) {
    if (VC.instance) {
        if (VC.surface) vkDestroySurfaceKHR(VC.instance, VC.surface, 0);
        if (VC.messenger && vkDestroyDebugUtilsMessengerEXT) vkDestroyDebugUtilsMessengerEXT(VC.instance, VC.messenger, 0);
        if (VC.messenger_addr && vkDestroyDebugUtilsMessengerEXT) vkDestroyDebugUtilsMessengerEXT(VC.instance, VC.messenger_addr, 0);
        vkDestroyInstance(VC.instance, 0);
    }
    VC.surface = 0;
    VC.messenger = VC.messenger_addr = 0;
    VC.instance = 0;
    VC.gpu = 0;
}

/* The device lost: what belongs to the device is let go of (the swapchain, the device), as the game's Reset keeps its
   Direct3D 9 object and lets its device's resources go; the instance, the surface and the GPU stay for the device made
   again (vk_core_remake). Before 25 November in the evening the instance went too: about a second more for each loss
   (loading the driver again: instance 1,006 ms of 1,045), for nothing a lost device asks. The counts (validation
   messages, losses) are kept. */
void vk_core_drop(void) {
    device_part_drop();
}

int vk_core_remake(void) {
    int fsaa = VC.fsaa;
    uint64_t t0 = SDL_GetTicksNS();
    device_part_drop();
    VC.lost = 0;
    VC.stale = 0;
    if (VC.instance && VC.gpu && VC.surface && !VC.surface_lost) {
        /* the same instance, surface and GPU: the device and the swapchain made again */
        if (make_device()) {
            pc_log("vulkan: the device made again on the same instance in %.1f ms", (double)(SDL_GetTicksNS() - t0) / 1e6);
            choose_samples(fsaa);
            make_swapchain();
            return 1;
        }
        /* refused (a GPU gone, a driver changed): everything made again, as at the start */
        pc_log("vulkan: the device cannot be made again on the same instance: the instance made again");
        device_part_drop();
    }
    instance_part_drop();
    VC.surface_lost = 0;
    VC.fse = 0;
    if (!core_make(g_validation_asked, fsaa)) {
        device_part_drop();
        instance_part_drop();
        VC.lost = 1; /* still lost: tried again later */
        return 0;
    }
    return 1;
}

int vk_core_surface_remake(void) {
    VkBool32 present = VK_FALSE;
    if (!VC.device) return 0;
    vkDeviceWaitIdle(VC.device);
    drop_swapchain_semaphores();
    if (VC.swapchain) vkDestroySwapchainKHR(VC.device, VC.swapchain, 0);
    VC.swapchain = 0;
    VC.image_count = 0;
    if (VC.surface) vkDestroySurfaceKHR(VC.instance, VC.surface, 0);
    VC.surface = 0;
    VC.fse_app = VC.fse_held = 0;
    if (!SDL_Vulkan_CreateSurface(VC.window, VC.instance, 0, &VC.surface)) {
        pc_log("vulkan: the surface lost is not made again yet (%s)", SDL_GetError());
        VC.surface = 0;
        return 0;
    }
    vkGetPhysicalDeviceSurfaceSupportKHR(VC.gpu, VC.family, VC.surface, &present);
    if (!present) {
        /* the queue cannot show on the new surface: the whole device is made again */
        pc_log("vulkan: the new surface cannot be shown by the queue family %u: the device is made again", VC.family);
        VC.lost = 1;
        VC.lost_frame = 0;
        VC.losses++;
        return 0;
    }
    VC.surface_lost = 0;
    VC.stale = 0;
    if (!make_swapchain()) return 0;
    pc_log("vulkan: the surface made again after VK_ERROR_SURFACE_LOST_KHR");
    return 1;
}

void vk_core_shutdown(void) {
    device_part_drop();
    instance_part_drop();
    if (VC.validation) pc_log("vulkan: validation: %u errors, %u warnings", VC.errors, VC.warnings);
}

void vk_core_messages(unsigned *errors, unsigned *warnings) {
    *errors = VC.errors;
    *warnings = VC.warnings;
}

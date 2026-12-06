/* SPDX-License-Identifier: GPL-3.0-or-later */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d9.h>

#include "orf_vidmode.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game's display modes (orf_vidmode.h). */

typedef IDirect3D9 *(WINAPI *Direct3DCreate9Fn)(UINT);

static IDirect3D9 *d3d_open(HMODULE *lib) {
    Direct3DCreate9Fn create;
    *lib = LoadLibraryW(L"d3d9.dll");
    create = *lib ? (Direct3DCreate9Fn)(void *)GetProcAddress(*lib, "Direct3DCreate9") : 0;
    return create ? create(D3D_SDK_VERSION) : 0;
}

static void identity(IDirect3D9 *d3d, UINT a, OrfAdapter *out) {
    D3DADAPTER_IDENTIFIER9 id;
    HMONITOR mon;
    MONITORINFO mi;
    memset(out, 0, sizeof(*out));
    if (FAILED(IDirect3D9_GetAdapterIdentifier(d3d, a, 0, &id))) return;
    snprintf(out->guid, sizeof(out->guid), "%.8lX-%.4X-%.4X-%.2X%.2X-%.2X%.2X%.2X%.2X%.2X%.2X", (unsigned long)id.DeviceIdentifier.Data1,
             (unsigned)id.DeviceIdentifier.Data2, (unsigned)id.DeviceIdentifier.Data3, id.DeviceIdentifier.Data4[0], id.DeviceIdentifier.Data4[1],
             id.DeviceIdentifier.Data4[2], id.DeviceIdentifier.Data4[3], id.DeviceIdentifier.Data4[4], id.DeviceIdentifier.Data4[5],
             id.DeviceIdentifier.Data4[6], id.DeviceIdentifier.Data4[7]);
    snprintf(out->name, sizeof(out->name), "%s", id.Description);
    out->vendor = (unsigned)id.VendorId;
    mon = IDirect3D9_GetAdapterMonitor(d3d, a);
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        out->screen_x = mi.rcMonitor.left;
        out->screen_y = mi.rcMonitor.top;
        out->screen_known = 1;
    }
}

int orf_adapters(OrfAdapter *out, int cap) {
    HMODULE lib;
    IDirect3D9 *d3d = d3d_open(&lib);
    UINT n, i;
    if (!d3d) {
        if (lib) FreeLibrary(lib);
        return -1;
    }
    n = IDirect3D9_GetAdapterCount(d3d);
    for (i = 0; i < n && (int)i < cap; i++) identity(d3d, i, &out[i]);
    IDirect3D9_Release(d3d);
    FreeLibrary(lib);
    return (int)(n < (UINT)cap ? n : (UINT)cap);
}

int orf_game_modes(int adapter, int min_w, int min_h, int max_w, OrfVideoMode **list, OrfAdapter *info) {
    static const D3DFORMAT k_formats[4] = {D3DFMT_X1R5G5B5, D3DFMT_R5G6B5, D3DFMT_A8R8G8B8, D3DFMT_X8R8G8B8};
    HMODULE lib;
    IDirect3D9 *d3d = d3d_open(&lib);
    int count = 0, room = 0, f;
    *list = 0;
    memset(info, 0, sizeof(*info));
    if (!d3d) {
        if (lib) FreeLibrary(lib);
        return -1;
    }
    if (adapter < 0 || (UINT)adapter >= IDirect3D9_GetAdapterCount(d3d)) {
        IDirect3D9_Release(d3d);
        FreeLibrary(lib);
        return -2;
    }
    identity(d3d, (UINT)adapter, info);
    if (info->vendor == 0x104A) max_w = 1024;
    for (f = 0; f < 4; f++) {
        UINT n = IDirect3D9_GetAdapterModeCount(d3d, (UINT)adapter, k_formats[f]), i;
        for (i = 0; i < n; i++) {
            D3DDISPLAYMODE m;
            int k;
            if (FAILED(IDirect3D9_EnumAdapterModes(d3d, (UINT)adapter, k_formats[f], i, &m))) continue;
            if ((int)m.Width < min_w || (int)m.Height < min_h || (int)m.Width > max_w || (int)m.Height > max_w) continue;
            for (k = 0; k < count && !((*list)[k].w == m.Width && (*list)[k].h == m.Height && (*list)[k].refresh == m.RefreshRate); k++) {
            }
            if (k < count) continue;
            if (count == room) {
                OrfVideoMode *p;
                room = room ? room * 2 : 64;
                p = (OrfVideoMode *)realloc(*list, sizeof(OrfVideoMode) * (size_t)room);
                if (!p) break;
                *list = p;
            }
            (*list)[count].w = m.Width, (*list)[count].h = m.Height, (*list)[count].refresh = m.RefreshRate;
            count++;
        }
    }
    IDirect3D9_Release(d3d);
    FreeLibrary(lib);
    return count;
}

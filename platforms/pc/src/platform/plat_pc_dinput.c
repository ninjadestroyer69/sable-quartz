/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "plat.h"
#include "pc.h"
#include "port.h"
#include "controls.h"
#include "ffb.h"
#include "orf_wheels.h"

#define DIRECTINPUT_VERSION 0x0800
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbt.h>
#include <dinput.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game's input devices and force feedback on the PC (plat.h: "the game's input devices", "force feedback"), through
   DirectInput 8 itself, as the game uses it (spec_pc_entrees 1, 2, 3.1, 5, 6; docs/PORTING_PC.md, "Commands"):

   - slots JOY1..JOY3: the first three game controllers DirectInput lists (DI8DEVCLASS_GAMECTRL, attached devices only,
     in its order), at the start and at each plat_joy_enumerate; with the port choice ~All Game Controllers (the PC's
     default) the next ones too, as JOY4.. up to PLAT_JOY_SLOTS_MAX (the game ignores them: a separate shifter); each opened in DirectInput's plain joystick format
     (c_dfDIJoystick: X, Y, Z, RX, RY, RZ, two sliders, 4 hats, 32 buttons), exclusive and in the background, the dead
     zone of the whole device at 0, each axis's range read (never set), as the game opens them (twice: open the three,
     close the three, open them again);
   - with the port choice ~Controllers Keep Their Slots (the PC's default), the slots the profile remembers
     (plat_joy_memory, beside its controller file): each remembered device back in its slot, the new ones in the free
     slots in DirectInput's order, a slot whose device is away left empty (the game's file names a control by its slot
     alone, so a pad plugged in before the wheel would take the wheel's controls); off, DirectInput's order (the game's);
   - each frame (plat_pad_read): Poll and the state of each slot; a failed read keeps the last values and sets lost,
     and the device is acquired again at most every 3 s (one timer for the three); the same device plugged again takes
     its slot back (DirectInput finds it by its instance); a new one waits for the next enumeration (option
     ControllerHotPlug=1: at once, in an empty slot, or its remembered one);
   - an XInput pad (its HID path holds "IG_", Microsoft's rule) with the port choice ~XInput Pads on (the PC's default):
     its slot, the place DirectInput's order gives it, is read through XInput instead (plat_pc_xinput.c: the same
     layout, its triggers also on axes of their own, its motors as a rumble pad's actuators); DirectInput's view of it
     is left out, so the pad is never there twice. With the choice off, DirectInput's view, as the game;
   - force feedback: DirectInput's effects as the game makes them (DIEFFECT, microseconds, cartesian directions on the
     axes' offsets in the format, a spring's on its actuators' objects (DIEFF_OBJECTIDS), DIEP_TYPESPECIFICPARAMS | DIEP_NORESTART updates, DISFFC_SETACTUATORSOFF / ON for the pause, the
     device's gain and the driver's centring spring set at the first effect);
   - the Logitech G27's rev lights: the game's escape to Logitech's driver;
   - each device with force feedback named from the wheels pack (packs/wheels beside rfpc.exe, orf_wheels.h: its USB
     identity and its product name), in the log; with the port choice ~Wheel Firmware Fixes (the PC's default) the
     firmware's particularities the port acts on: a periodic effect made a sine on a wheel whose firmware plays only
     sines (its pack's trait, or a waveform the device refused), the game's gain carried by each effect when the driver
     refuses the device's gain (docs/PORTING_PC.md, "The wheels' makers");
   - the cooperative window: the game's window once it is open (pc_joy_window), the helper window before it and without
     one (Headless);
   - the game's keyboard (plat_keys): DirectInput's system keyboard in its key format (DIK codes), its cooperative level
     from the controller file's Keyboard Flags (1 foreground, 4 the Windows key allowed: without it the key is blocked
     while the game is in front), the other way round once if refused, acquired again at once after a failed read
     (sub_4A8140, sub_4A5920); never exclusive (bit 2), which would also stop the window messages the port's text boxes
     read (docs/PORTING_PC.md, "Commands"). Without the game's window, SDL's keyboard state (plat_pc_input.c).
   SDL does not see these devices (SDL_HINT_JOYSTICK_DIRECTINPUT is 0, plat_pc.c): its DirectInput joysticks would take
   the same devices exclusively, and its haptics differ from DirectInput's (docs/PORTING_PC.md, "Commands"). */

static const DWORD k_axis_ofs[PLAT_JOY_AXES] = {DIJOFS_X,  DIJOFS_Y,  DIJOFS_Z,         DIJOFS_RX,
                                                DIJOFS_RY, DIJOFS_RZ, DIJOFS_SLIDER(0), DIJOFS_SLIDER(1)};
static const char *const k_axis_name[PLAT_JOY_AXES] = {"X", "Y", "Z", "RX", "RY", "RZ", "S0", "S1"};

typedef struct Slot {
    IDirectInputDevice8W *dev;
    int xpad;           /* an XInput pad (plat_pc_xinput.c) instead of a DirectInput device */
    int sim;            /* a device of the test words (joysim) instead: its number + 1 */
    GUID instance;      /* DirectInput's identity of the device: its instance, its product (a HID device's vendor and */
    GUID product;       /* product), its product name (an XInput pad's too, whose info.name is the port's) */
    char di_name[64];
    PlatJoyInfo info;
    DWORD act_id[PLAT_JOY_AXES];  /* the object (dwType) of each actuator, in the device's order (info.actuator) */
    DWORD axis_id[PLAT_JOY_AXES]; /* the object at each axis of the format, 0 when absent */
    PlatJoyState state; /* the last read that worked; lost when the last one failed */
    int prepared;       /* plat_ffb_device done since the last release */
    int g27;            /* the product name holds "Logitech G27": the game's lights object */
    int led_failed;     /* the lights' escape refused once (logged once) */
    const OrfWheelModel *model; /* the wheels pack's model of the device, 0 not recognised (or no force feedback) */
    int sine_only;      /* every periodic effect a sine (~Wheel Firmware Fixes: its pack's trait, or a waveform refused) */
    DWORD fx_gain;      /* the game's gain each effect carries (10000 x FFB Gain) when the driver refused the device's
                           gain; 0: the device's */
    int gain_asked;     /* the device's gain plat_ffb_device asked (-1 not prepared), and whether the driver took it */
    int gain_taken;
} Slot;

static IDirectInput8W *g_di;
static HWND g_hwnd;
/* The slots' lock (the game's input mutex, spec_pc_entrees 1.2 and 16): the main thread's reading, enumeration and
   answers against the input thread's samples of Fixed Rate Inputs (plat_joy_sample). Taken at the entry points only. */
static SRWLOCK g_joy_lock = SRWLOCK_INIT;
static int g_started, g_hotplug;
static volatile LONG g_arrival;   /* a device arrived (WM_DEVICECHANGE), for ControllerHotPlug */
static uint64_t g_hotplug_until;   /* look for new devices until then */
static uint64_t g_hotplug_last;
static Slot g_slot[PLAT_JOY_SLOTS_MAX];
static uint64_t g_retry_us; /* the last attempt to acquire a lost device again (one timer for the three slots) */
static int g_retry_done;
static int g_xmode = -1;   /* ~XInput Pads at the last enumeration */
static int g_all_mode = -1; /* ~All Game Controllers at the last enumeration */
static HWND g_game_hwnd;   /* the game's window (pc_joy_window), DirectInput's cooperative window once open */
static IDirectInputDevice8W *g_kbd; /* the game's keyboard */
static int g_kbd_flags = 1, g_kbd_ok;

/* ---- the wheels pack (packs/wheels beside rfpc.exe: orf_wheels.h) ----
   Read once, at the first enumeration: every .ini of the folder, in the order of their names. */
static OrfWheelTable g_wheels;
static int g_wheels_read;

static void wheels_read(void) {
    WIN32_FIND_DATAW fd;
    wchar_t wdir[1024], pat[1100];
    char dir[1024];
    HANDLE h;
    int files = 0;
    if (g_wheels_read) return;
    g_wheels_read = 1;
    snprintf(dir, sizeof(dir), "%s/" ORF_WHEELS_DIR, pc_exe_dir());
    if (!MultiByteToWideChar(CP_UTF8, 0, dir, -1, wdir, 1024)) return;
    _snwprintf(pat, 1100, L"%ls/*.ini", wdir);
    pat[1099] = 0;
    h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            wchar_t path[1400];
            char name[160];
            FILE *f;
            _snwprintf(path, 1400, L"%ls/%ls", wdir, fd.cFileName);
            path[1399] = 0;
            f = _wfopen(path, L"rb");
            if (!f) continue;
            if (fseek(f, 0, SEEK_END) == 0) {
                long n = ftell(f);
                char *t = n > 0 && n < (1 << 20) ? malloc((size_t)n + 1) : 0;
                if (t && fseek(f, 0, SEEK_SET) == 0 && fread(t, 1, (size_t)n, f) == (size_t)n) {
                    t[n] = 0;
                    if (!WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, (int)sizeof(name), 0, 0)) name[0] = 0;
                    orf_wheels_parse(&g_wheels, t, name);
                    files++;
                }
                free(t);
            }
            fclose(f);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    pc_log("rfpc: the wheels pack: %d models from %d files of %s", g_wheels.n, files, dir);
}

/* The device's model (a device with force feedback), its traits (~Wheel Firmware Fixes), the log's line. */
static void slot_model(Slot *sl, int s, unsigned long vendor, unsigned long product, int quiet) {
    int how = 0;
    char d[300];
    sl->model = 0;
    sl->sine_only = 0;
    sl->fx_gain = 0;
    if (!sl->info.ffb) return;
    wheels_read();
    sl->model = orf_wheels_match(&g_wheels, sl->di_name, (unsigned)vendor, (unsigned)product, &how);
    /* its trait; the port choice is read at each effect (the profile's options come after the first enumeration) */
    if (sl->model && (sl->model->traits & ORF_TRAIT_SINE_ONLY)) sl->sine_only = 1;
    if (quiet) return;
    if (sl->model) {
        orf_wheel_describe(sl->model, d, sizeof(d));
        pc_log("rfpc: JOY%d \"%s\": the wheel recognised as %s, by %s", s + 1, sl->di_name, d,
               how == 3 ? "its USB identity and its name" : how == 2 ? "its USB identity" : "its name");
    } else {
        pc_log("rfpc: JOY%d \"%s\" (%04lx:%04lx): a wheel the wheels pack does not name (not recognised: the calibration measures it all)", s + 1,
               sl->di_name, vendor, product);
    }
}

static HWND coop_window(void) {
    return g_game_hwnd ? g_game_hwnd : g_hwnd;
}

static int slot_used(int s) {
    return g_slot[s].dev || g_slot[s].xpad || g_slot[s].sim;
}

static int guid_zero(const GUID *g) {
    static const GUID zero;
    return IsEqualGUID(g, &zero);
}

static void utf8_of(const WCHAR *w, char *out, int cap);

/* ---- the test words' game controllers (joysim; window.txt, joysim.txt at the start) ----
   Devices with a DirectInput identity of their own (instance, product, name) that the tests list in an order of their
   choice instead of the machine's, plug in and out, and move (each has the format's 8 axes, 32 buttons, a hat; force
   feedback on X when asked): the slots' rules (DirectInput's order, ~Controllers Keep Their Slots, ControllerHotPlug)
   then act on them as on real devices. */
#define SIM_MAX 16
#define SIM_FX_BASE 2000
typedef struct SimDev {
    char id[24];
    GUID instance, product;
    char name[64];
    int ffb;
    PlatJoyState state;
} SimDev;
static struct {
    int on;             /* the list below stands for DirectInput's */
    SimDev dev[SIM_MAX];
    int ndev;
    int list[SIM_MAX];  /* the devices DirectInput lists, in its order */
    int nlist;
    int fx;             /* effects made on them (handles SIM_FX_BASE..) */
} g_jsim;

static int sim_of(const GUID *instance) {
    int k;
    for (k = 0; g_jsim.on && k < g_jsim.ndev; k++) {
        if (IsEqualGUID(&g_jsim.dev[k].instance, instance)) return k;
    }
    return -1;
}

static int sim_listed(int k) {
    int i;
    for (i = 0; i < g_jsim.nlist; i++) {
        if (g_jsim.list[i] == k) return 1;
    }
    return 0;
}

/* ---- the slots the profile remembers (port choice ~Controllers Keep Their Slots) ---- */

typedef struct JoyMem {
    int on;               /* a device remembered in this slot */
    GUID instance, product;
    char name[64];        /* DirectInput's product name, UTF-8 */
} JoyMem;
static JoyMem g_mem[PLAT_JOY_SLOTS_MAX];
static char g_mem_path[1024]; /* the profile's file (plat_joy_memory), "" none */
static int g_mem_ready;       /* g_mem holds the profile's slots: the enumerations place the devices by it */
static int g_mem_placed;      /* the slots now were placed by it (off again: back to DirectInput's order) */
static int g_keep_mode = -1;  /* ~Controllers Keep Their Slots at the last enumeration */

static int keep_on(void) {
    return port_on(PORT_KEEP_CONTROLLER_SLOTS);
}

/* ---- the helper window: DirectInput's cooperative level needs one (message-only, like SDL's own) ---- */

static LRESULT CALLBACK helper_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DEVICECHANGE && wp == DBT_DEVICEARRIVAL) InterlockedExchange(&g_arrival, 1);
    return DefWindowProcW(h, msg, wp, lp);
}

static int helper_window(void) {
    WNDCLASSEXW wc;
    HINSTANCE inst = GetModuleHandleW(0);
    if (g_hwnd) return 1;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = helper_proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"rfpc_dinput";
    RegisterClassExW(&wc);
    g_hwnd = CreateWindowExW(0, L"rfpc_dinput", L"rfpc DirectInput", 0, 0, 0, 0, 0, HWND_MESSAGE, 0, inst, 0);
    if (!g_hwnd) {
        pc_log("rfpc: DirectInput: no helper window (error %lu): no game controller", (unsigned long)GetLastError());
        return 0;
    }
    if (g_hotplug) {
        DEV_BROADCAST_DEVICEINTERFACE_W f;
        memset(&f, 0, sizeof(f));
        f.dbcc_size = sizeof(f);
        f.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
        RegisterDeviceNotificationW(g_hwnd, &f, DEVICE_NOTIFY_WINDOW_HANDLE | DEVICE_NOTIFY_ALL_INTERFACE_CLASSES);
    }
    return 1;
}

static void helper_pump(void) {
    MSG msg;
    if (!g_hwnd) return;
    while (PeekMessageW(&msg, g_hwnd, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

/* ---- opening the slots (HWInput::Setup, sub_4B3D70) ---- */

/* The game controllers DirectInput lists (attached, in its order), or the test words' list (joysim). */
#define LIST_MAX 32
typedef struct EnumList {
    DIDEVICEINSTANCEW inst[LIST_MAX];
    int n;      /* listed, LIST_MAX at most */
    int beyond; /* listed past LIST_MAX (never in a slot) */
} EnumList;

/* The slots the enumeration fills: the game's three, or every one with the port choice ~All Game Controllers. */
static int g_slots_max = PLAT_JOY_SLOTS;

static BOOL CALLBACK enum_cb(LPCDIDEVICEINSTANCEW d, LPVOID ref) {
    EnumList *l = (EnumList *)ref;
    if (l->n < LIST_MAX) l->inst[l->n++] = *d;
    else l->beyond++;
    return DIENUM_CONTINUE;
}

static void list_devices(EnumList *l) {
    int i;
    memset(l, 0, sizeof(*l));
    if (g_jsim.on) {
        for (i = 0; i < g_jsim.nlist && l->n < LIST_MAX; i++) {
            const SimDev *d = &g_jsim.dev[g_jsim.list[i]];
            DIDEVICEINSTANCEW *o = &l->inst[l->n++];
            o->dwSize = sizeof(*o);
            o->guidInstance = d->instance;
            o->guidProduct = d->product;
            o->dwDevType = DI8DEVTYPE_GAMEPAD;
            MultiByteToWideChar(CP_UTF8, 0, d->name, -1, o->tszProductName, MAX_PATH);
            MultiByteToWideChar(CP_UTF8, 0, d->name, -1, o->tszInstanceName, MAX_PATH);
        }
        return;
    }
    if (g_di) IDirectInput8_EnumDevices(g_di, DI8DEVCLASS_GAMECTRL, enum_cb, l, DIEDFL_ATTACHEDONLY);
}

/* ---- which slot each device takes ---- */

enum { WHY_ORDER, WHY_THERE, WHY_SAME, WHY_MODEL, WHY_NEW, WHY_AWAY_SLOT };

typedef struct Place {
    signed char slot_of[LIST_MAX];          /* the slot of each listed device, -1 none */
    unsigned char why[LIST_MAX];            /* WHY_* */
    signed char dev_in[PLAT_JOY_SLOTS_MAX]; /* the listed device of each slot, -1 none */
} Place;

static int same_model(const DIDEVICEINSTANCEW *d, const JoyMem *m) {
    char name[64];
    utf8_of(d->tszProductName, name, (int)sizeof(name));
    return IsEqualGUID(&d->guidProduct, &m->product) && strcmp(name, m->name) == 0;
}

/* The slots [0, max) of the listed devices. taken[s]: -1 the slot is free; i >= 0 it holds listed device i, which stays
   (a device's arrival: the slots in use keep their devices); -2 it holds a device the list no longer shows (lost: it
   waits for it, for the same model with the memory, never for another).
   - mem 0 (the game's rule, spec_pc_entrees 1.1): the devices in DirectInput's order in the free slots in order;
   - mem 1 (~Controllers Keep Their Slots, the profile's memory g_mem): each remembered slot first takes the same
     device (its instance), then the slots still waiting the same model (product and name), each the first one left in
     DirectInput's order: identical models in their remembered order; then the new devices, in DirectInput's order,
     take the free slots (those the memory keeps for no device), and when none is left the slots of the remembered
     devices that are away. */
static void place(const EnumList *l, int max, const int *taken, int mem, Place *p) {
    int i, s, step;
    for (i = 0; i < LIST_MAX; i++) {
        p->slot_of[i] = -1;
        p->why[i] = WHY_ORDER;
    }
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        p->dev_in[s] = -1;
        if (s < max && taken[s] >= 0 && taken[s] < l->n) {
            p->dev_in[s] = (signed char)taken[s];
            p->slot_of[taken[s]] = (signed char)s;
            p->why[taken[s]] = WHY_THERE;
        }
    }
    for (step = 0; mem && step < 2; step++) {
        for (s = 0; s < max; s++) {
            if (!g_mem[s].on || p->dev_in[s] >= 0 || taken[s] >= 0) continue;
            for (i = 0; i < l->n; i++) {
                if (p->slot_of[i] >= 0) continue;
                if (step == 0 ? IsEqualGUID(&l->inst[i].guidInstance, &g_mem[s].instance) : same_model(&l->inst[i], &g_mem[s])) break;
            }
            if (i == l->n) continue;
            p->dev_in[s] = (signed char)i;
            p->slot_of[i] = (signed char)s;
            p->why[i] = step == 0 ? WHY_SAME : WHY_MODEL;
        }
    }
    for (step = 0; step < (mem ? 2 : 1); step++) {
        for (i = 0; i < l->n; i++) {
            if (p->slot_of[i] >= 0) continue;
            for (s = 0; s < max; s++) {
                if (p->dev_in[s] >= 0 || taken[s] != -1) continue;
                if (!mem || (step == 1) == (g_mem[s].on != 0)) break;
            }
            if (s == max) continue;
            p->dev_in[s] = (signed char)i;
            p->slot_of[i] = (signed char)s;
            p->why[i] = !mem ? WHY_ORDER : step == 0 ? WHY_NEW : WHY_AWAY_SLOT;
        }
    }
}

static void vendor_product(const GUID *product, unsigned long *vendor, unsigned long *id) {
    *vendor = (unsigned long)(product->Data1 & 0xFFFF);
    *id = (unsigned long)(product->Data1 >> 16);
}

/* The journal of a placing by the memory: each slot remembered or filled, and why. */
static void place_log(const EnumList *l, const Place *p, int max, const char *when) {
    int s, i, rem = 0, out = 0;
    for (s = 0; s < max; s++) rem += g_mem[s].on;
    for (i = 0; i < l->n; i++) out += p->slot_of[i] < 0;
    pc_log("rfpc: slots %s by the profile's memory (~Controllers Keep Their Slots, %s): %d game controller%s listed, %d slot%s remembered",
           when, g_mem_path, l->n, l->n == 1 ? "" : "s", rem, rem == 1 ? "" : "s");
    for (s = 0; s < max; s++) {
        char name[64];
        unsigned long v, d;
        i = p->dev_in[s];
        if (i < 0) {
            if (!g_mem[s].on) continue;
            vendor_product(&g_mem[s].product, &v, &d);
            pc_log("rfpc: slots: JOY%d left empty: \"%s\" (vendor %04lx product %04lx), remembered there, is not plugged in", s + 1,
                   g_mem[s].name, v, d);
            continue;
        }
        utf8_of(l->inst[i].tszProductName, name, (int)sizeof(name));
        vendor_product(&l->inst[i].guidProduct, &v, &d);
        if (p->why[i] == WHY_AWAY_SLOT) {
            unsigned long v2, d2;
            vendor_product(&g_mem[s].product, &v2, &d2);
            pc_log("rfpc: slots: JOY%d \"%s\" (vendor %04lx product %04lx): new, listed %d of %d; no free slot left: in the slot of \"%s\" "
                   "(vendor %04lx product %04lx), remembered there and away",
                   s + 1, name, v, d, i + 1, l->n, g_mem[s].name, v2, d2);
        } else {
            pc_log("rfpc: slots: JOY%d \"%s\" (vendor %04lx product %04lx): %s, listed %d of %d", s + 1, name, v, d,
                   p->why[i] == WHY_SAME    ? "remembered there (the same device)"
                   : p->why[i] == WHY_MODEL ? "remembered there (the same product and name, another instance: another USB port, or its twin)"
                   : p->why[i] == WHY_THERE ? "already there"
                                            : "new, in the first free slot",
                   i + 1, l->n);
        }
    }
    for (i = 0; i < l->n && out; i++) {
        char name[64];
        if (p->slot_of[i] >= 0) continue;
        utf8_of(l->inst[i].tszProductName, name, (int)sizeof(name));
        pc_log("rfpc: slots: \"%s\" (listed %d of %d) left out: no slot left", name, i + 1, l->n);
    }
}

/* ---- the profile's file of its slots ---- */

static void guid_text(const GUID *g, char *out, size_t cap) {
    snprintf(out, cap, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned long)g->Data1, (unsigned)g->Data2, (unsigned)g->Data3,
             g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
}

static int guid_parse(const char *s, GUID *g) {
    unsigned long d1;
    unsigned d2, d3, b[8];
    int k;
    if (sscanf(s, " {%8lx-%4x-%4x-%2x%2x-%2x%2x%2x%2x%2x%2x}", &d1, &d2, &d3, &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7]) != 11)
        return 0;
    g->Data1 = (DWORD)d1;
    g->Data2 = (WORD)d2;
    g->Data3 = (WORD)d3;
    for (k = 0; k < 8; k++) g->Data4[k] = (BYTE)b[k];
    return 1;
}

static FILE *open_utf8(const char *path, const wchar_t *mode) {
    wchar_t *w = pc_wide(path);
    FILE *f = w ? _wfopen(w, mode) : 0;
    free(w);
    return f;
}

/* Reads the file: a [JOYn] section per slot remembered, its Name, Instance and Product. 0 when there is none. */
static int mem_read(const char *path, JoyMem *mem) {
    char line[300];
    FILE *f = open_utf8(path, L"rb");
    int cur = -1, s;
    memset(mem, 0, sizeof(JoyMem) * PLAT_JOY_SLOTS_MAX);
    if (!f) return 0;
    while (fgets(line, sizeof(line), f)) {
        size_t n = strlen(line);
        int k;
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
        if (line[0] == '[') {
            cur = sscanf(line, "[JOY%d]", &k) == 1 && k >= 1 && k <= PLAT_JOY_SLOTS_MAX ? k - 1 : -1;
            continue;
        }
        if (cur < 0) continue;
        if (strncmp(line, "Name=", 5) == 0) snprintf(mem[cur].name, sizeof(mem[cur].name), "%s", line + 5);
        else if (strncmp(line, "Instance=", 9) == 0 && guid_parse(line + 9, &mem[cur].instance)) mem[cur].on = 1;
        else if (strncmp(line, "Product=", 8) == 0) guid_parse(line + 8, &mem[cur].product);
    }
    fclose(f);
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        if (mem[s].on && guid_zero(&mem[s].instance)) mem[s].on = 0;
    }
    return 1;
}

/* Writes g_mem when it differs from the file: 1 when written. */
static int mem_write(void) {
    char text[8192], *old = 0;
    size_t n = 0, nold = 0;
    int s, ok;
    FILE *f;
    n += (size_t)snprintf(text + n, sizeof(text) - n,
                          "// Open-rFactor: the game controller of each slot (JOY1, JOY2...) for this profile, port choice ~Controllers Keep Their Slots.\r\n"
                          "// The controller file beside it names a control by its slot alone (JOY1 B18): at each enumeration the port puts each\r\n"
                          "// device back in its slot, by its DirectInput instance, else its product and name. Written by the port; delete it to\r\n"
                          "// forget the devices (the slots of the moment are then remembered).\r\n");
    for (s = 0; s < PLAT_JOY_SLOTS_MAX && n < sizeof(text); s++) {
        char gi[48], gp[48];
        unsigned long v, d;
        if (!g_mem[s].on) continue;
        guid_text(&g_mem[s].instance, gi, sizeof(gi));
        guid_text(&g_mem[s].product, gp, sizeof(gp));
        vendor_product(&g_mem[s].product, &v, &d);
        n += (size_t)snprintf(text + n, sizeof(text) - n, "\r\n[JOY%d]\r\nName=%s\r\nInstance=%s\r\nProduct=%s\r\n// vendor %04lx product %04lx\r\n", s + 1,
                              g_mem[s].name, gi, gp, v, d);
    }
    if (n >= sizeof(text)) n = sizeof(text) - 1;
    f = open_utf8(g_mem_path, L"rb");
    if (f) {
        old = (char *)malloc(sizeof(text) + 1);
        nold = old ? fread(old, 1, sizeof(text) + 1, f) : 0;
        fclose(f);
    }
    ok = !(old && nold == n && memcmp(old, text, n) == 0);
    free(old);
    if (!ok) return 0;
    f = open_utf8(g_mem_path, L"wb");
    if (!f) {
        pc_log("rfpc: slots: %s not written", g_mem_path);
        return 0;
    }
    ok = fwrite(text, 1, n, f) == n;
    fclose(f);
    return ok;
}

/* The device in slot s remembered there (and nowhere else). A device without a DirectInput identity (the test's
   simulated XInput pad) is not. */
static int mem_take(int s) {
    Slot *sl = &g_slot[s];
    int t;
    if (!slot_used(s) || guid_zero(&sl->instance)) return 0;
    for (t = 0; t < PLAT_JOY_SLOTS_MAX; t++) {
        if (t != s && g_mem[t].on && IsEqualGUID(&g_mem[t].instance, &sl->instance)) memset(&g_mem[t], 0, sizeof(g_mem[t]));
    }
    g_mem[s].on = 1;
    g_mem[s].instance = sl->instance;
    g_mem[s].product = sl->product;
    snprintf(g_mem[s].name, sizeof(g_mem[s].name), "%s", sl->di_name);
    return 1;
}

static void mem_log(const char *what) {
    char line[900] = "";
    int s;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        if (g_mem[s].on)
            snprintf(line + strlen(line), sizeof(line) - strlen(line), "%sJOY%d \"%s\"", line[0] ? ", " : "", s + 1, g_mem[s].name);
    }
    pc_log("rfpc: slots: %s %s: %s", what, g_mem_path, line[0] ? line : "no device");
}

/* The game's list of a device's actuators (sub_4A5580, EnumObjects on its axes): each axis object DirectInput flags as
   an actuator, in the device's order, 8 at most, kept by its object (dwType: the game's springs name their axes by
   object, DIEFF_OBJECTIDS). Its axis in the format is the one whose object it is (axis_id). Never its dwOfs: that is
   the device's own offset, not the format's (a Cammus wheel base lists its X at 0x1C, slider 1's offset in the
   format; read as an offset of the format it made the wheel's actuator slider 1, so no steering effect, and a spring
   on slider 1 that DirectInput refused). */
static BOOL CALLBACK actuator_cb(LPCDIDEVICEOBJECTINSTANCEW o, LPVOID ref) {
    Slot *sl = (Slot *)ref;
    PlatJoyInfo *ji = &sl->info;
    int a, k;
    if (!(o->dwFlags & DIDOI_FFACTUATOR)) return DIENUM_CONTINUE;
    k = ji->actuators++;
    sl->act_id[k] = o->dwType;
    ji->actuator[k] = PLAT_AXIS_NONE;
    for (a = 0; a < PLAT_JOY_AXES; a++) {
        if (sl->axis_id[a] && sl->axis_id[a] == o->dwType) {
            ji->actuator[k] = (unsigned char)a;
            break;
        }
    }
    return ji->actuators < PLAT_JOY_AXES ? DIENUM_CONTINUE : DIENUM_STOP;
}

static void utf8_of(const WCHAR *w, char *out, int cap) {
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, 0, 0)) out[0] = 0;
    out[cap - 1] = 0;
}

/* What the game reads of an opened device (sub_4A82D0): its product name, declared buttons and hats, force feedback,
   which of the format's axes it has and the range of each (as the device gives it), its actuators in its own order. */
static void slot_describe(Slot *sl, const DIDEVICEINSTANCEW *inst, const DIDEVCAPS *caps) {
    PlatJoyInfo *ji = &sl->info;
    int a;
    memset(ji, 0, sizeof(*ji));
    memset(sl->act_id, 0, sizeof(sl->act_id));
    memset(sl->axis_id, 0, sizeof(sl->axis_id));
    utf8_of(inst->tszProductName, ji->name, (int)sizeof(ji->name));
    ji->buttons = (int)caps->dwButtons;
    ji->hats = (int)caps->dwPOVs;
    ji->ffb = (caps->dwFlags & DIDC_FORCEFEEDBACK) != 0;
    for (a = 0; a < PLAT_JOY_AXES; a++) {
        DIDEVICEOBJECTINSTANCEW oi;
        DIPROPRANGE r;
        ji->range_min[a] = 0;
        ji->range_max[a] = 65535;
        memset(&oi, 0, sizeof(oi));
        oi.dwSize = sizeof(oi);
        if (FAILED(IDirectInputDevice8_GetObjectInfo(sl->dev, &oi, k_axis_ofs[a], DIPH_BYOFFSET))) continue;
        ji->axes |= 1u << a;
        sl->axis_id[a] = oi.dwType;
        memset(&r, 0, sizeof(r));
        r.diph.dwSize = sizeof(r);
        r.diph.dwHeaderSize = sizeof(r.diph);
        r.diph.dwObj = k_axis_ofs[a];
        r.diph.dwHow = DIPH_BYOFFSET;
        if (SUCCEEDED(IDirectInputDevice8_GetProperty(sl->dev, DIPROP_RANGE, &r.diph))) {
            ji->range_min[a] = (int)r.lMin;
            ji->range_max[a] = (int)r.lMax;
        }
    }
    if (ji->ffb) IDirectInputDevice8_EnumObjects(sl->dev, actuator_cb, sl, DIDFT_AXIS);
    sl->g27 = strstr(ji->name, "Logitech G27") != 0;
}

static void slot_close(Slot *sl) {
    if (sl->dev) {
        IDirectInputDevice8_Unacquire(sl->dev);
        IDirectInputDevice8_Release(sl->dev);
    }
    if (sl->xpad) pc_xpad_detach((int)(sl - g_slot));
    memset(sl, 0, sizeof(*sl));
}

/* Opens a slot's device as the game does: data format, exclusive background cooperation, capabilities, dead zone 0
   for the whole device, acquired. A device that DirectInput lists but cannot open leaves its slot empty. */
static int slot_open(int s, const DIDEVICEINSTANCEW *inst, int quiet) {
    Slot *sl = &g_slot[s];
    DIDEVCAPS caps;
    DIPROPDWORD dz;
    HRESULT hr;
    int h, ok = 1;
    slot_close(sl);
    if (FAILED(IDirectInput8_CreateDevice(g_di, &inst->guidInstance, &sl->dev, 0))) {
        sl->dev = 0;
        return 0;
    }
    sl->instance = inst->guidInstance;
    sl->product = inst->guidProduct;
    utf8_of(inst->tszProductName, sl->di_name, (int)sizeof(sl->di_name));
    IDirectInputDevice8_Unacquire(sl->dev);
    if (FAILED(IDirectInputDevice8_SetDataFormat(sl->dev, &c_dfDIJoystick))) {
        slot_close(sl);
        return 0;
    }
    memset(&caps, 0, sizeof(caps));
    caps.dwSize = sizeof(caps);
    hr = IDirectInputDevice8_SetCooperativeLevel(sl->dev, coop_window(), DISCL_EXCLUSIVE | DISCL_BACKGROUND);
    if (FAILED(hr) || FAILED(IDirectInputDevice8_GetCapabilities(sl->dev, &caps))) {
        /* The game stops the opening there; the device keeps its slot and its reads fail. */
        ok = 0;
    } else {
        memset(&dz, 0, sizeof(dz));
        dz.diph.dwSize = sizeof(dz);
        dz.diph.dwHeaderSize = sizeof(dz.diph);
        dz.diph.dwHow = DIPH_DEVICE;
        dz.dwData = 0;
        IDirectInputDevice8_SetProperty(sl->dev, DIPROP_DEADZONE, &dz.diph);
        hr = IDirectInputDevice8_Acquire(sl->dev);
        if (FAILED(hr) && !quiet) pc_log("rfpc: JOY%d: not acquired (0x%08lx): read again every 3 s", s + 1, (unsigned long)hr);
    }
    slot_describe(sl, inst, &caps);
    for (h = 0; h < PLAT_JOY_HATS; h++) sl->state.hat[h] = PLAT_HAT_CENTRED;
    if (!quiet) {
        char axes[80] = "", act[160] = "";
        int a;
        for (a = 0; a < PLAT_JOY_AXES; a++) {
            if (!(sl->info.axes & (1u << a))) continue;
            snprintf(axes + strlen(axes), sizeof(axes) - strlen(axes), "%s%s", axes[0] ? " " : "", k_axis_name[a]);
            if (sl->info.range_min[a] != 0 || sl->info.range_max[a] != 65535)
                snprintf(axes + strlen(axes), sizeof(axes) - strlen(axes), "[%d..%d]", sl->info.range_min[a], sl->info.range_max[a]);
        }
        for (a = 0; a < sl->info.actuators; a++) {
            if (sl->info.actuator[a] < PLAT_JOY_AXES)
                snprintf(act + strlen(act), sizeof(act) - strlen(act), "%s%s", act[0] ? " " : "", k_axis_name[sl->info.actuator[a]]);
            else
                snprintf(act + strlen(act), sizeof(act) - strlen(act), "%sobject 0x%lx (no axis of the format)", act[0] ? " " : "",
                         (unsigned long)sl->act_id[a]);
        }
        pc_log("rfpc: JOY%d \"%s\" (DirectInput, vendor %04lx product %04lx): axes %s, %d buttons, %d hats, force feedback %s%s%s%s", s + 1,
               sl->info.name, (unsigned long)(inst->guidProduct.Data1 & 0xFFFF), (unsigned long)(inst->guidProduct.Data1 >> 16),
               axes[0] ? axes : "none", sl->info.buttons, sl->info.hats, sl->info.ffb ? "on " : "none", sl->info.ffb ? act : "",
               sl->g27 ? ", G27 lights" : "", ok ? "" : " (not opened: no exclusive access)");
    }
    slot_model(sl, s, (unsigned long)(inst->guidProduct.Data1 & 0xFFFF), (unsigned long)(inst->guidProduct.Data1 >> 16), quiet);
    return 1;
}

/* The device's HID path (DIPROP_GUIDANDPATH), UTF-8; "" when DirectInput does not give it. */
static void device_path(const DIDEVICEINSTANCEW *inst, char *out, int cap) {
    IDirectInputDevice8W *d = 0;
    DIPROPGUIDANDPATH gp;
    out[0] = 0;
    if (FAILED(IDirectInput8_CreateDevice(g_di, &inst->guidInstance, &d, 0)) || !d) return;
    memset(&gp, 0, sizeof(gp));
    gp.diph.dwSize = sizeof(gp);
    gp.diph.dwHeaderSize = sizeof(gp.diph);
    gp.diph.dwHow = DIPH_DEVICE;
    if (SUCCEEDED(IDirectInputDevice8_GetProperty(d, DIPROP_GUIDANDPATH, &gp.diph))) utf8_of(gp.wszPath, out, cap);
    IDirectInputDevice8_Release(d);
}

/* An XInput device as DirectInput lists it: "IG_" in its HID path (Microsoft, "XInput and DirectInput"). */
static int xinput_path(const char *p) {
    for (; *p; p++) {
        if ((p[0] == 'I' || p[0] == 'i') && (p[1] == 'G' || p[1] == 'g') && p[2] == '_') return 1;
    }
    return 0;
}

/* A slot filled with the device DirectInput lists there: an XInput pad through XInput with ~XInput Pads on (its SDL
   gamepad found), every other one through DirectInput. wait_xpad (ControllerHotPlug): an XInput pad whose SDL gamepad is
   not there yet leaves the slot empty (0), to be looked for again, rather than DirectInput's view of it. */
static int slot_fill_wait(int s, const DIDEVICEINSTANCEW *inst, int quiet, int wait_xpad);

static int slot_fill(int s, const DIDEVICEINSTANCEW *inst, int quiet) {
    return slot_fill_wait(s, inst, quiet, 0);
}

/* A test words' device in slot s (joysim): its identity, the format's 8 axes, 32 buttons, a hat, its force feedback on
   X. */
static int slot_sim(int s, int k, int quiet) {
    Slot *sl = &g_slot[s];
    const SimDev *d = &g_jsim.dev[k];
    char gi[48];
    int a;
    slot_close(sl);
    sl->sim = k + 1;
    sl->instance = d->instance;
    sl->product = d->product;
    snprintf(sl->di_name, sizeof(sl->di_name), "%s", d->name);
    snprintf(sl->info.name, sizeof(sl->info.name), "%s", d->name);
    sl->info.buttons = PLAT_JOY_BUTTONS;
    sl->info.hats = 1;
    sl->info.axes = (1u << PLAT_JOY_AXES) - 1;
    for (a = 0; a < PLAT_JOY_AXES; a++) sl->info.range_max[a] = 65535;
    sl->info.ffb = d->ffb;
    sl->info.actuators = d->ffb ? 1 : 0;
    sl->info.actuator[0] = PLAT_AXIS_X;
    sl->state = d->state;
    if (!quiet) {
        unsigned long v, p;
        guid_text(&d->instance, gi, sizeof(gi));
        vendor_product(&d->product, &v, &p);
        pc_log("rfpc: JOY%d \"%s\" (the test words' device %s, instance %s, vendor %04lx product %04lx): axes X Y Z RX RY RZ S0 S1, 32 buttons, "
               "1 hats, force feedback %s",
               s + 1, d->name, d->id, gi, v, p, d->ffb ? "on X" : "none");
    }
    {
        unsigned long v, p;
        vendor_product(&d->product, &v, &p);
        slot_model(sl, s, v, p, quiet);
    }
    return 1;
}

static int slot_fill_wait(int s, const DIDEVICEINSTANCEW *inst, int quiet, int wait_xpad) {
    char path[300];
    int k = sim_of(&inst->guidInstance);
    if (k >= 0) return slot_sim(s, k, quiet);
    device_path(inst, path, (int)sizeof(path));
    if (xinput_path(path)) {
        unsigned vendor = (unsigned)(inst->guidProduct.Data1 & 0xFFFF), product = (unsigned)(inst->guidProduct.Data1 >> 16);
        if (g_xmode) {
            Slot *sl = &g_slot[s];
            int h;
            slot_close(sl);
            if (pc_xpad_attach(s, path, vendor, product, quiet)) {
                sl->xpad = 1;
                sl->instance = inst->guidInstance;
                sl->product = inst->guidProduct;
                utf8_of(inst->tszProductName, sl->di_name, (int)sizeof(sl->di_name));
                pc_xpad_info(s, &sl->info);
                for (h = 0; h < PLAT_JOY_HATS; h++) sl->state.hat[h] = PLAT_HAT_CENTRED;
                return 1;
            }
            if (wait_xpad) return 0;
            if (!quiet) pc_log("rfpc: JOY%d: an XInput pad whose SDL gamepad was not found: read through DirectInput", s + 1);
        } else if (!quiet) {
            pc_log("rfpc: JOY%d: an XInput pad, read as DirectInput shows it (~XInput Pads 0: the triggers on Z, no motors)", s + 1);
        }
    }
    return slot_open(s, inst, quiet);
}

/* Tests: the simulated XInput pad of window.txt ("xpad on") in the first empty slot, when no slot holds one. */
void pc_joy_take_simulated(void) {
    int s, h;
    AcquireSRWLockExclusive(&g_joy_lock);
    for (s = 0; s < g_slots_max; s++) {
        if (slot_used(s)) continue;
        if (pc_xpad_attach(s, "", 0, 0, 0)) {
            g_slot[s].xpad = 1;
            pc_xpad_info(s, &g_slot[s].info);
            for (h = 0; h < PLAT_JOY_HATS; h++) g_slot[s].state.hat[h] = PLAT_HAT_CENTRED;
        }
        break;
    }
    ReleaseSRWLockExclusive(&g_joy_lock);
}

/* ---- the test words of the slots (window.txt, and joysim.txt at the start of a test run) ----
     joysim dev ID N VVVV:PPPP [ffb] NAME   a game controller of the tests: instance N (a number, or a {GUID}),
                                            DirectInput's product of USB vendor VVVV and product PPPP (hexadecimal),
                                            product name NAME (the rest of the line), force feedback on X with "ffb"
     joysim list [ID ...]                   DirectInput lists these, in this order, instead of the machine's devices
     joysim plug ID / unplug ID             ID listed last (an arrival: ControllerHotPlug's look) / no longer listed (its
                                            slot's reads fail: lost)
     joysim press ID B / release ID B       button B (1..32) of ID
     joysim axis ID A V                     axis A (X Y Z RX RY RZ S0 S1) of ID at V (0..65535; 32767 at the start)
     joysim enum                            the game's enumeration again (ffb_enumerate, ffb_reset: as when a force
                                            feedback option was touched in a session)
     joysim slots                           each slot's device (log)
     joysim save                            the controller file saved (controls_save: the slots remembered)
     joysim capture NAME                    the controls page's wait for the command NAME ('_' for a space)
     joysim off                             the machine's devices again (enumerated again) */

static int sim_find(const char *id) {
    int k;
    for (k = 0; k < g_jsim.ndev; k++) {
        if (_stricmp(g_jsim.dev[k].id, id) == 0) return k;
    }
    return -1;
}

static void sim_unlist(int k) {
    int i, j = 0;
    for (i = 0; i < g_jsim.nlist; i++) {
        if (g_jsim.list[i] != k) g_jsim.list[j++] = g_jsim.list[i];
    }
    g_jsim.nlist = j;
}

/* One test word (under the slots' lock); 1 when known. at_start: joysim.txt, before the first enumeration (the
   commands that need the game wait for window.txt). */
static int sim_command(const char *line, int at_start, int *enum_again, int *after) {
    char word[16] = {0}, a1[24] = {0}, a2[48] = {0}, a3[48] = {0};
    int n = sscanf(line, "%15s %23s %47s %47s", word, a1, a2, a3), k;
    *enum_again = *after = 0;
    if (n < 2 || _stricmp(word, "joysim") != 0) return 0;
    if (_stricmp(a1, "dev") == 0 && n >= 4) {
        SimDev *d;
        unsigned vendor = 0, product = 0;
        const char *rest;
        int ffb = 0, a, h;
        char id[24], inst[48], vp[24];
        if (sscanf(line, "%*s %*s %23s %47s %23s", id, inst, vp) != 3 || sscanf(vp, "%x:%x", &vendor, &product) != 2) {
            pc_log("rfpc: test: joysim dev: ID N VVVV:PPPP [ffb] NAME");
            return 1;
        }
        k = sim_find(id);
        if (k < 0) {
            if (g_jsim.ndev >= SIM_MAX) return 1;
            k = g_jsim.ndev++;
        }
        d = &g_jsim.dev[k];
        memset(d, 0, sizeof(*d));
        snprintf(d->id, sizeof(d->id), "%s", id);
        if (!guid_parse(inst, &d->instance)) {
            /* A number: {0000000N-0000-0000-0000-4A4F5953494D} ("JOYSIM"). */
            static const BYTE tail[8] = {0, 0, 'J', 'O', 'Y', 'S', 'I', 'M'};
            d->instance.Data1 = (DWORD)strtoul(inst, 0, 0);
            memcpy(d->instance.Data4, tail, 8);
        }
        /* DirectInput's product of a HID device: MAKELONG(vendor, product), then "PIDVID". */
        d->product.Data1 = (DWORD)((product << 16) | (vendor & 0xFFFF));
        memcpy(d->product.Data4, "\0\0PIDVID", 8);
        rest = strstr(line, vp) + strlen(vp);
        while (*rest == ' ') rest++;
        if (_strnicmp(rest, "ffb ", 4) == 0) {
            ffb = 1;
            rest += 4;
            while (*rest == ' ') rest++;
        }
        d->ffb = ffb;
        snprintf(d->name, sizeof(d->name), "%s", rest);
        for (a = 0; a < PLAT_JOY_AXES; a++) d->state.axis[a] = 32767;
        for (h = 0; h < PLAT_JOY_HATS; h++) d->state.hat[h] = PLAT_HAT_CENTRED;
        return 1;
    }
    if (_stricmp(a1, "list") == 0) {
        const char *p = strstr(line, "list") + 4;
        char id[24];
        int used;
        g_jsim.on = 1;
        g_jsim.nlist = 0;
        while (sscanf(p, "%23s%n", id, &used) == 1) {
            p += used;
            k = sim_find(id);
            if (k >= 0 && g_jsim.nlist < SIM_MAX && !sim_listed(k)) g_jsim.list[g_jsim.nlist++] = k;
            else if (k < 0) pc_log("rfpc: test: joysim: no device %s", id);
        }
        return 1;
    }
    if (at_start) return 1;
    if (_stricmp(a1, "off") == 0) {
        g_jsim.on = 0;
        *enum_again = 1;
        return 1;
    }
    if (_stricmp(a1, "enum") == 0) {
        *enum_again = 1;
        return 1;
    }
    if (_stricmp(a1, "save") == 0 || _stricmp(a1, "capture") == 0) {
        *after = 1; /* the game's part, outside the lock */
        return 1;
    }
    if (_stricmp(a1, "slots") == 0) {
        int s;
        for (s = 0; s < g_slots_max; s++) {
            const Slot *sl = &g_slot[s];
            if (!slot_used(s) && !(g_mem_ready && g_mem[s].on) && s >= PLAT_JOY_SLOTS) continue;
            if (slot_used(s))
                pc_log("rfpc: test: JOY%d \"%s\"%s%s%s", s + 1, sl->di_name, sl->sim ? " = " : "", sl->sim ? g_jsim.dev[sl->sim - 1].id : "",
                       sl->state.lost ? " (lost)" : "");
            else
                pc_log("rfpc: test: JOY%d empty%s%s%s", s + 1, g_mem_ready && g_mem[s].on ? " (kept for \"" : "",
                       g_mem_ready && g_mem[s].on ? g_mem[s].name : "", g_mem_ready && g_mem[s].on ? "\", away)" : "");
        }
        return 1;
    }
    k = sim_find(a2);
    if (k < 0) {
        pc_log("rfpc: test: joysim %s: no device %s", a1, a2);
        return 1;
    }
    if (_stricmp(a1, "plug") == 0) {
        if (!sim_listed(k) && g_jsim.nlist < SIM_MAX) g_jsim.list[g_jsim.nlist++] = k;
        InterlockedExchange(&g_arrival, 1);
    } else if (_stricmp(a1, "unplug") == 0) {
        sim_unlist(k);
    } else if (_stricmp(a1, "press") == 0 || _stricmp(a1, "release") == 0) {
        int b = atoi(a3);
        if (b >= 1 && b <= PLAT_JOY_BUTTONS) {
            if (_stricmp(a1, "press") == 0) g_jsim.dev[k].state.buttons |= 1u << (b - 1);
            else g_jsim.dev[k].state.buttons &= ~(1u << (b - 1));
        }
    } else if (_stricmp(a1, "axis") == 0 && n >= 4) {
        int a, v = 32767;
        sscanf(line, "%*s %*s %*s %*s %d", &v);
        for (a = 0; a < PLAT_JOY_AXES && _stricmp(a3, k_axis_name[a]) != 0; a++) {
        }
        if (a < PLAT_JOY_AXES) g_jsim.dev[k].state.axis[a] = v;
        else pc_log("rfpc: test: joysim axis: no axis %s", a3);
    } else {
        pc_log("rfpc: test: joysim %s not known", a1);
    }
    return 1;
}

int pc_joy_test_command(const char *line) {
    int known, again = 0, after = 0;
    AcquireSRWLockExclusive(&g_joy_lock);
    known = sim_command(line, 0, &again, &after);
    ReleaseSRWLockExclusive(&g_joy_lock);
    if (!known) return 0;
    if (again) {
        /* The game's re-enumeration (sub_4BC3B0: the effects freed, the devices listed again, the effects made again). */
        ffb_enumerate();
        ffb_reset();
    }
    if (after) {
        char word[16], a1[24], name[64] = "";
        sscanf(line, "%15s %23s %63s", word, a1, name);
        if (_stricmp(a1, "save") == 0) {
            controls_save();
        } else {
            int c = controls_find(name);
            if (c >= 0) controls_capture_command(c);
            pc_log("rfpc: test: joysim capture %s: %s", name, c >= 0 ? "the controls page's wait opened" : "no such command");
        }
    }
    return 1;
}

/* joysim.txt in the run folder of a test run (autotest.txt there): its devices and list at the start, before the
   first enumeration (the test of the start's slots and of a profile's first load). Kept. */
static void sim_start_file(void) {
    char path[1024], line[160];
    FILE *f;
    int again, after, n = 0;
    if (!pc_test_run()) return;
    snprintf(path, sizeof(path), "%s/joysim.txt", plat_port_dir());
    f = open_utf8(path, L"rb");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = 0;
        if (!len || line[0] == ';' || line[0] == '#') continue;
        n += sim_command(line, 1, &again, &after);
    }
    fclose(f);
    pc_log("rfpc: test: joysim.txt: %d lines; the game controllers are the test words' (%d listed)", n, g_jsim.nlist);
}

static void enumerate(void) {
    EnumList l;
    Place p;
    int taken[PLAT_JOY_SLOTS_MAX];
    int s, i, pass, placed = 0, xmode = port_on(PORT_XINPUT_PADS), all = port_on(PORT_ALL_CONTROLLERS), keep = keep_on(), mem;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) slot_close(&g_slot[s]);
    if (!g_di && !g_jsim.on) return;
    if (xmode != g_xmode)
        pc_log("rfpc: ~XInput Pads %d: %s", xmode,
               xmode ? "an XInput pad is read through XInput, in its DirectInput place (its triggers apart, its motors)"
                     : "an XInput pad as DirectInput shows it (the game's)");
    g_xmode = xmode;
    if (all != g_all_mode)
        pc_log("rfpc: ~All Game Controllers %d: %s", all,
               all ? "every game controller takes a slot, those after the first three as JOY4.. (the game ignores them)"
                   : "the first three game controllers, the next ones ignored (the game's)");
    g_all_mode = all;
    if (keep != g_keep_mode)
        pc_log("rfpc: ~Controllers Keep Their Slots %d: %s", keep,
               keep ? "each game controller goes back to the slot the profile remembers for it, the new ones to the free slots"
                    : "the slots in DirectInput's order of the devices (the game's)");
    g_keep_mode = keep;
    g_slots_max = all ? PLAT_JOY_SLOTS_MAX : PLAT_JOY_SLOTS;
    list_devices(&l);
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) taken[s] = -1;
    mem = keep && g_mem_ready;
    place(&l, g_slots_max, taken, mem, &p);
    /* The game opens the three, closes them and opens them again (spec_pc_entrees 1.1). */
    for (pass = 0; pass < 2; pass++) {
        for (s = 0; s < g_slots_max; s++) {
            if (p.dev_in[s] >= 0) slot_fill(s, &l.inst[p.dev_in[s]], pass == 0);
        }
        if (pass == 0) {
            for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) slot_close(&g_slot[s]);
        }
    }
    for (i = 0; i < l.n; i++) placed += p.slot_of[i] >= 0;
    g_mem_placed = mem;
    if (l.n == 0) pc_log("rfpc: no game controller (DirectInput): JOY1 to JOY3 empty");
    if (mem) place_log(&l, &p, g_slots_max, "enumerated");
    else if (keep) pc_log("rfpc: slots in DirectInput's order: no profile's memory yet (~Controllers Keep Their Slots puts the devices back at its load)");
    if (placed < l.n + l.beyond) {
        char name[64];
        int more = l.n + l.beyond - placed;
        for (i = 0; i < l.n && p.slot_of[i] >= 0; i++) {
        }
        name[0] = 0;
        if (i < l.n) utf8_of(l.inst[i].tszProductName, name, (int)sizeof(name));
        pc_log("rfpc: %d more game controller%s ignored, the first \"%s\" (vendor %04lx product %04lx): %s", more, more > 1 ? "s" : "", name,
               i < l.n ? (unsigned long)(l.inst[i].guidProduct.Data1 & 0xFFFF) : 0ul, i < l.n ? (unsigned long)(l.inst[i].guidProduct.Data1 >> 16) : 0ul,
               all ? "past the port's slots" : "the game reads the first three (~All Game Controllers=\"1\" takes them)");
    }
}

/* The slots the memory (or, off, DirectInput's order) would give the devices now differ from the slots in use: a
   device in another slot, a slot to fill or to empty. A slot whose device is lost (no longer listed) and that would be
   left empty counts as the same (its device would be away: nothing for an enumeration to do there). */
static int slots_differ(void) {
    EnumList l;
    Place p;
    int taken[PLAT_JOY_SLOTS_MAX];
    int s, max = port_on(PORT_ALL_CONTROLLERS) ? PLAT_JOY_SLOTS_MAX : PLAT_JOY_SLOTS;
    if (!g_di && !g_jsim.on) return 0;
    list_devices(&l);
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) taken[s] = -1;
    place(&l, max, taken, keep_on() && g_mem_ready, &p);
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        int want = p.dev_in[s], i;
        if (want >= 0) {
            if (!slot_used(s) || !IsEqualGUID(&g_slot[s].instance, &l.inst[want].guidInstance)) return 1;
            continue;
        }
        if (!slot_used(s) || guid_zero(&g_slot[s].instance)) continue;
        for (i = 0; i < l.n && !IsEqualGUID(&g_slot[s].instance, &l.inst[i].guidInstance); i++) {
        }
        if (i < l.n) return 1;
    }
    return 0;
}

int plat_joy_memory(const char *path) {
    int change = 0, keep, s;
    AcquireSRWLockExclusive(&g_joy_lock);
    pc_joy_start();
    keep = keep_on();
    if (keep != g_keep_mode)
        pc_log("rfpc: ~Controllers Keep Their Slots %d for this profile: %s", keep,
               keep ? "each game controller goes back to the slot the profile remembers for it"
                    : "the slots in DirectInput's order of the devices (the game's), nothing remembered");
    g_keep_mode = keep;
    snprintf(g_mem_path, sizeof(g_mem_path), "%s", keep && path ? path : "");
    g_mem_ready = 0;
    memset(g_mem, 0, sizeof(g_mem));
    if (g_mem_path[0]) {
        if (mem_read(g_mem_path, g_mem)) {
            mem_log("the profile's memory read from");
        } else {
            /* A profile's first load with the choice: the slots as they are now. */
            for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) mem_take(s);
            mem_write();
            mem_log("no memory yet for this profile: the slots as they are now remembered in");
        }
        g_mem_ready = 1;
        change = slots_differ();
    } else if (g_mem_placed) {
        /* The choice off (or no profile): back to DirectInput's order if the slots came from a profile's memory. */
        change = slots_differ();
    }
    if (change) pc_log("rfpc: slots: the profile's slots differ from those in use: the game controllers enumerated again");
    ReleaseSRWLockExclusive(&g_joy_lock);
    return change;
}

void plat_joy_memory_save(void) {
    int s;
    AcquireSRWLockExclusive(&g_joy_lock);
    if (g_mem_path[0] && g_mem_ready && keep_on()) {
        for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) mem_take(s);
        if (mem_write()) mem_log("the slots remembered again in");
    }
    ReleaseSRWLockExclusive(&g_joy_lock);
}

void pc_joy_start(void) {
    HRESULT hr;
    if (g_started) return;
    g_started = 1;
    /* The dedicated program imports no DirectInput (spec_multijoueur 7.4): no device, no force feedback, ever. */
    if (pc_dedicated()) return;
    /* On unless rfpc.ini says ControllerHotPlug=0: on by default since 27 November 2026, the user's wish. */
    g_hotplug = pc_setting_int("ControllerHotPlug", 1) != 0;
    /* The port's message-only window: DirectInput's cooperative window without the game's (Headless), and the device
       notices of the option ControllerHotPlug. With the game's window and without the option, none. */
    if ((!g_game_hwnd || g_hotplug) && !helper_window() && !g_game_hwnd) return;
    hr = DirectInput8Create(GetModuleHandleW(0), DIRECTINPUT_VERSION, &IID_IDirectInput8W, (void **)&g_di, 0);
    if (FAILED(hr)) {
        g_di = 0;
        pc_log("rfpc: DirectInput 8 not available (0x%08lx): no game controller", (unsigned long)hr);
        return;
    }
    sim_start_file();
    enumerate();
    if (g_hotplug) pc_log("rfpc: ControllerHotPlug=1: a new game controller takes an empty slot at once (the game waits for its next enumeration)");
}

void plat_joy_enumerate(void) {
    AcquireSRWLockExclusive(&g_joy_lock);
    pc_joy_start();
    pc_log("rfpc: game controllers enumerated again");
    enumerate();
    ReleaseSRWLockExclusive(&g_joy_lock);
}

/* ---- reading, once a frame (sub_4A80B0, sub_4A5F70) ---- */

/* Poll and the device's state in the plain joystick format, into st (its lost flag untouched). */
static int dev_read(IDirectInputDevice8W *dev, PlatJoyState *st) {
    DIJOYSTATE js;
    int a, h, b;
    IDirectInputDevice8_Poll(dev);
    if (FAILED(IDirectInputDevice8_GetDeviceState(dev, sizeof(js), &js))) return 0;
    {
        const LONG v[PLAT_JOY_AXES] = {js.lX, js.lY, js.lZ, js.lRx, js.lRy, js.lRz, js.rglSlider[0], js.rglSlider[1]};
        for (a = 0; a < PLAT_JOY_AXES; a++) st->axis[a] = (int)v[a];
    }
    for (h = 0; h < PLAT_JOY_HATS; h++) st->hat[h] = LOWORD(js.rgdwPOV[h]) == 0xFFFF ? PLAT_HAT_CENTRED : (int)js.rgdwPOV[h];
    st->buttons = 0;
    for (b = 0; b < PLAT_JOY_BUTTONS; b++) {
        if (js.rgbButtons[b] & 0x80) st->buttons |= 1u << b;
    }
    return 1;
}

/* A test words' device: its state while it is listed (plugged in), its lost flag untouched; 0 once it is not. */
static int sim_read(int s, PlatJoyState *st) {
    int k = g_slot[s].sim - 1, lost = st->lost;
    if (k < 0 || !sim_listed(k)) return 0;
    *st = g_jsim.dev[k].state;
    st->lost = lost;
    return 1;
}

static int slot_read(int s) {
    if (g_slot[s].sim) return sim_read(s, &g_slot[s].state);
    return dev_read(g_slot[s].dev, &g_slot[s].state);
}

/* ControllerHotPlug=1: devices DirectInput lists that are in no slot go to the empty slots, in its order; with the
   profile's memory (~Controllers Keep Their Slots), each to its remembered slot (the same model's too when the
   device remembered there is lost: plugged into another port, DirectInput gives it another instance), the new ones to
   the free slots, as at an enumeration. */
static void hotplug(void) {
    EnumList l;
    Place p;
    int taken[PLAT_JOY_SLOTS_MAX], fresh[LIST_MAX];
    uint64_t now = thread_now_us();
    int s, i, k = 0, n = 0, empty = 0;
    if (InterlockedExchange(&g_arrival, 0)) g_hotplug_until = now + 5000000u;
    if (now > g_hotplug_until || now - g_hotplug_last < 500000u) return;
    g_hotplug_last = now;
    if (!g_di && !g_jsim.on) return;
    list_devices(&l);
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        taken[s] = -1;
        if (!slot_used(s)) continue;
        taken[s] = -2;
        for (i = 0; i < l.n; i++) {
            if (IsEqualGUID(&l.inst[i].guidInstance, &g_slot[s].instance)) taken[s] = i;
        }
    }
    if (keep_on() && g_mem_ready) {
        place(&l, g_slots_max, taken, 1, &p);
        for (s = 0; s < g_slots_max; s++) {
            char name[64];
            i = p.dev_in[s];
            if (i < 0 || taken[s] == i) continue;
            /* A lost device's slot given to its twin: its effects freed first (made again at the next Reset FFB). */
            if (taken[s] == -2) plat_ffb_release(s);
            if (!slot_fill_wait(s, &l.inst[i], 0, 1)) continue;
            g_mem_placed = 1;
            utf8_of(l.inst[i].tszProductName, name, (int)sizeof(name));
            pc_log("rfpc: ControllerHotPlug: JOY%d \"%s\": %s", s + 1, name,
                   p.why[i] == WHY_SAME    ? "remembered there (the same device)"
                   : p.why[i] == WHY_MODEL ? "remembered there (the same product and name, another instance)"
                   : p.why[i] == WHY_NEW   ? "new, in the first free slot"
                                           : "new, in the slot of a remembered device that is away (no free slot left)");
        }
        return;
    }
    for (s = 0; s < g_slots_max; s++) empty += taken[s] == -1;
    if (!empty) return;
    /* The devices in no slot, the first ones as many as the empty slots. */
    for (i = 0; i < l.n && n < empty; i++) {
        for (s = 0; s < PLAT_JOY_SLOTS_MAX && taken[s] != i; s++) {
        }
        if (s == PLAT_JOY_SLOTS_MAX) fresh[n++] = i;
    }
    for (s = 0; s < g_slots_max && k < n; s++) {
        if (taken[s] != -1) continue;
        /* An XInput pad SDL does not show yet (a Bluetooth pad waking up) is looked for again at the next look; the
           slot takes the next device. */
        while (k < n && !slot_fill_wait(s, &l.inst[fresh[k]], 0, 1)) k++;
        if (k < n) pc_log("rfpc: ControllerHotPlug: a new game controller in JOY%d", s + 1);
        k++;
    }
}

static void joy_read(void) {
    uint64_t now;
    int s, failed = 0;
    if (!g_started) pc_joy_start();
    helper_pump();
    if (g_hotplug) hotplug();
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        Slot *sl = &g_slot[s];
        if (!slot_used(s)) continue;
        if (sl->xpad ? pc_xpad_read(s, &sl->state) : slot_read(s)) {
            if (sl->state.lost) pc_log("rfpc: JOY%d read again", s + 1);
            sl->state.lost = 0;
        } else {
            if (!sl->state.lost) pc_log("rfpc: JOY%d lost (unplugged or taken): its last values kept, acquired again every 3 s", s + 1);
            sl->state.lost = 1;
            failed = 1;
        }
    }
    pc_xpad_frame();
    if (!failed) return;
    /* A lost device acquired again at most every 3 s (one timer for the three), then read again; an XInput pad's
       gamepad looked for again. */
    now = thread_now_us();
    if (g_retry_done && now - g_retry_us < 3000000u) return;
    g_retry_us = now;
    g_retry_done = 1;
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        Slot *sl = &g_slot[s];
        if (!slot_used(s) || !sl->state.lost) continue;
        if (sl->xpad) {
            if (pc_xpad_reattach(s) && pc_xpad_read(s, &sl->state)) sl->state.lost = 0;
            continue;
        }
        if (sl->dev) IDirectInputDevice8_Acquire(sl->dev);
        if (slot_read(s)) {
            sl->state.lost = 0;
            pc_log("rfpc: JOY%d acquired again", s + 1);
        }
    }
}

void pc_joy_read(void) {
    AcquireSRWLockExclusive(&g_joy_lock);
    joy_read();
    ReleaseSRWLockExclusive(&g_joy_lock);
}

int plat_joy_info(int slot, PlatJoyInfo *out) {
    int on;
    AcquireSRWLockExclusive(&g_joy_lock);
    pc_joy_start();
    on = slot >= 0 && slot < PLAT_JOY_SLOTS_MAX && slot_used(slot);
    if (on) {
        unsigned long v, p;
        *out = g_slot[slot].info;
        vendor_product(&g_slot[slot].product, &v, &p);
        out->vendor = (unsigned)v;
        out->product = (unsigned)p;
    }
    ReleaseSRWLockExclusive(&g_joy_lock);
    return on;
}

int plat_joy_state(int slot, PlatJoyState *out) {
    int h, on;
    AcquireSRWLockExclusive(&g_joy_lock);
    on = slot >= 0 && slot < PLAT_JOY_SLOTS_MAX && slot_used(slot);
    if (on) {
        *out = g_slot[slot].state;
    } else {
        memset(out, 0, sizeof(*out));
        for (h = 0; h < PLAT_JOY_HATS; h++) out->hat[h] = PLAT_HAT_CENTRED;
    }
    ReleaseSRWLockExclusive(&g_joy_lock);
    return on;
}

int plat_joy_xpad(int slot, PlatJoyState *rest) {
    int on;
    AcquireSRWLockExclusive(&g_joy_lock);
    on = slot >= 0 && slot < PLAT_JOY_SLOTS_MAX && slot_used(slot) && g_slot[slot].xpad;
    ReleaseSRWLockExclusive(&g_joy_lock);
    if (on && rest) pc_xpad_rest(rest);
    return on;
}

/* The input thread's sample (Fixed Rate Inputs, sub_4AB950 -> sub_4A7CE0 -> sub_4A5F70): the slot's device read now,
   as the frame's reading reads it (Poll and its state; an XInput pad through XInput itself); a failed read gives the
   last values with lost set, as the game keeps them (the 3 s retry stays the frame's). */
int plat_joy_sample(int slot, PlatJoyState *out) {
    int on;
    AcquireSRWLockExclusive(&g_joy_lock);
    on = g_started && slot >= 0 && slot < PLAT_JOY_SLOTS_MAX && slot_used(slot);
    if (on) {
        Slot *sl = &g_slot[slot];
        *out = sl->state;
        if (sl->xpad) {
            if (!pc_xpad_sample(slot, out)) out->lost = 1;
        } else if (sl->sim) {
            if (!sim_read(slot, out)) out->lost = 1;
        } else if (!dev_read(sl->dev, out)) {
            *out = sl->state;
            out->lost = 1;
        }
    }
    ReleaseSRWLockExclusive(&g_joy_lock);
    return on;
}

int plat_joy_can_sample(void) {
    return 1;
}

/* ---- force feedback (sub_4A84F0, sub_4AA060; spec_pc_entrees 5) ---- */

#define FX_MAX 32
static struct {
    IDirectInputEffect *e;
    int slot, type, refused;
} g_fx[FX_MAX];
/* The last plat_ffb_create's or plat_ffb_update's result (plat_ffb_last_result; the caller holds its lock around both) */
static volatile LONG g_ffb_hr;

typedef struct FxParams {
    DIEFFECT eff;
    DWORD axes[PLAT_JOY_AXES];
    LONG dir[PLAT_JOY_AXES];
    DIENVELOPE env;
    DIPERIODIC per;
    DICONSTANTFORCE con;
    DICONDITION cond[PLAT_JOY_AXES];
} FxParams;

static DWORD level_of(int v) {
    if (v < 0) v = -v;
    return (DWORD)(v > 10000 ? 10000 : v);
}

/* The DIEFFECT of an effect as the game fills it (sub_4A84F0): cartesian direction on the axes' offsets in the format
   (DIEFF_OBJECTOFFSETS), a spring's on its actuators' objects (DIEFF_OBJECTIDS: the game's springs take the objects its
   enumeration of the device's actuators gave, axis k the actuator of rank k), the duration, the effect's gain, no
   trigger button, no start delay, the envelope when it has times, the type's own parameters. */
static const GUID *fx_params(const Slot *sl, const PlatFfbEffect *e, FxParams *p) {
    static const GUID *const waves[5] = {&GUID_Sine, &GUID_Square, &GUID_Triangle, &GUID_SawtoothUp, &GUID_SawtoothDown};
    const GUID *g = 0;
    int n = e->axes < 1 ? 1 : e->axes > PLAT_JOY_AXES ? PLAT_JOY_AXES : e->axes, k;
    int by_id = e->type == PLAT_FFB_SPRING;
    memset(p, 0, sizeof(*p));
    for (k = 0; k < n; k++) {
        if (by_id) {
            /* The object of the axis named, or the actuator of rank k for one that is none of the format's axes. */
            p->axes[k] = e->axis[k] < PLAT_JOY_AXES ? sl->axis_id[e->axis[k]] : k < sl->info.actuators ? sl->act_id[k] : 0;
        } else {
            p->axes[k] = k_axis_ofs[e->axis[k] < PLAT_JOY_AXES ? e->axis[k] : 0];
        }
        p->dir[k] = e->dir[k];
    }
    p->eff.dwSize = sizeof(DIEFFECT);
    p->eff.dwFlags = DIEFF_CARTESIAN | (by_id ? DIEFF_OBJECTIDS : DIEFF_OBJECTOFFSETS);
    p->eff.dwDuration = e->duration_us;
    p->eff.dwSamplePeriod = 0;
    p->eff.dwGain = (DWORD)(e->gain < 0 ? 0 : e->gain);
    /* ~Wheel Firmware Fixes: a driver that refused the device's gain (plat_ffb_device): each effect carries the game's
       gain instead, so that its force slider still acts (the same product: the effect's gain and the device's multiply) */
    if (sl->fx_gain) p->eff.dwGain = (DWORD)(((unsigned long long)p->eff.dwGain * sl->fx_gain + 5000) / 10000);
    p->eff.dwTriggerButton = DIEB_NOTRIGGER;
    p->eff.dwTriggerRepeatInterval = 0;
    p->eff.cAxes = (DWORD)n;
    p->eff.rgdwAxes = p->axes;
    p->eff.rglDirection = p->dir;
    p->eff.dwStartDelay = 0;
    if (e->attack_us || e->fade_us) {
        p->env.dwSize = sizeof(p->env);
        p->env.dwAttackLevel = level_of(e->attack_level);
        p->env.dwAttackTime = e->attack_us;
        p->env.dwFadeLevel = level_of(e->fade_level);
        p->env.dwFadeTime = e->fade_us;
        p->eff.lpEnvelope = &p->env;
    }
    switch (e->type) {
    case PLAT_FFB_PERIODIC:
        /* a wheel whose firmware plays only sines (~Wheel Firmware Fixes): a sine of the same period and magnitude */
        g = sl->sine_only && port_on(PORT_WHEEL_FIRMWARE) ? &GUID_Sine : waves[e->wave >= 0 && e->wave < 5 ? e->wave : 0];
        p->per.dwMagnitude = level_of(e->magnitude);
        p->per.lOffset = e->offset;
        p->per.dwPhase = 0;
        p->per.dwPeriod = e->period_us;
        p->eff.cbTypeSpecificParams = sizeof(p->per);
        p->eff.lpvTypeSpecificParams = &p->per;
        break;
    case PLAT_FFB_CONSTANT:
        g = &GUID_ConstantForce;
        p->con.lMagnitude = e->level;
        p->eff.cbTypeSpecificParams = sizeof(p->con);
        p->eff.lpvTypeSpecificParams = &p->con;
        break;
    case PLAT_FFB_FRICTION:
    case PLAT_FFB_DAMPER:
    case PLAT_FFB_SPRING:
        g = e->type == PLAT_FFB_FRICTION ? &GUID_Friction : e->type == PLAT_FFB_DAMPER ? &GUID_Damper : &GUID_Spring;
        for (k = 0; k < n; k++) {
            p->cond[k].lOffset = e->cond[k].offset;
            p->cond[k].lPositiveCoefficient = e->cond[k].pos_coef;
            p->cond[k].lNegativeCoefficient = e->cond[k].neg_coef;
            p->cond[k].dwPositiveSaturation = level_of(e->cond[k].pos_sat);
            p->cond[k].dwNegativeSaturation = level_of(e->cond[k].neg_sat);
            p->cond[k].lDeadBand = e->cond[k].dead_band;
        }
        p->eff.cbTypeSpecificParams = (DWORD)(sizeof(DICONDITION) * (size_t)n);
        p->eff.lpvTypeSpecificParams = p->cond;
        p->eff.lpEnvelope = 0;
        break;
    default:
        break;
    }
    return g;
}

static Slot *ffb_slot(int slot) {
    if (slot < 0 || slot >= PLAT_JOY_SLOTS_MAX || !g_slot[slot].dev) return 0;
    return &g_slot[slot];
}

/* The first effect on a device (sub_4A84F0): unacquired, its gain set, the driver's centring spring off, acquired
   again; without the centring off, no effect is made on it. */
int plat_ffb_device(int slot, int gain) {
    Slot *sl = ffb_slot(slot);
    DIPROPDWORD p;
    HRESULT hr, hr_gain;
    DWORD g = (DWORD)(gain < 0 ? 0 : gain > 10000 ? 10000 : gain);
    if (pc_xpad_in(slot)) return pc_xpad_ffb_device(slot, gain);
    if (slot >= 0 && slot < PLAT_JOY_SLOTS_MAX && g_slot[slot].sim) {
        /* A test words' device: its effects are only written down (the slot they would play on). */
        sl = &g_slot[slot];
        sl->prepared = sl->info.ffb;
        sl->gain_asked = (int)g;
        sl->gain_taken = 1;
        if (sl->prepared) pc_log("rfpc: JOY%d force feedback: the test words' device \"%s\", device gain %lu", slot + 1, sl->di_name, (unsigned long)g);
        return sl->prepared;
    }
    if (!sl || !sl->info.ffb) return 0;
    IDirectInputDevice8_Unacquire(sl->dev);
    memset(&p, 0, sizeof(p));
    p.diph.dwSize = sizeof(p);
    p.diph.dwHeaderSize = sizeof(p.diph);
    p.diph.dwHow = DIPH_DEVICE;
    p.dwData = g;
    hr_gain = IDirectInputDevice8_SetProperty(sl->dev, DIPROP_FFGAIN, &p.diph);
    sl->gain_asked = (int)g;
    sl->gain_taken = SUCCEEDED(hr_gain);
    p.dwData = DIPROPAUTOCENTER_OFF;
    hr = IDirectInputDevice8_SetProperty(sl->dev, DIPROP_AUTOCENTER, &p.diph);
    IDirectInputDevice8_Acquire(sl->dev);
    sl->prepared = SUCCEEDED(hr);
    /* a driver without the device's gain (a firmware without the PID's device gain report: Linux's pidff then skips it
       too): the game's force slider would do nothing; with ~Wheel Firmware Fixes each effect carries it (fx_params) */
    sl->fx_gain = FAILED(hr_gain) && g < 10000 && port_on(PORT_WHEEL_FIRMWARE) ? (g ? g : 1) : 0;
    if (sl->prepared)
        pc_log("rfpc: JOY%d force feedback: device gain %lu (FFB Gain x 10000%s), the driver's centring spring off", slot + 1, (unsigned long)g,
               SUCCEEDED(hr_gain) ? "" : sl->fx_gain ? "; refused by the driver: each effect carries it (~Wheel Firmware Fixes)" : "; refused by the driver");
    else pc_log("rfpc: JOY%d force feedback: the centring spring cannot be turned off (0x%08lx): no effect on it", slot + 1, (unsigned long)hr);
    return sl->prepared;
}

int plat_ffb_create(const PlatFfbEffect *e) {
    Slot *sl = ffb_slot(e->slot);
    FxParams p;
    const GUID *g;
    IDirectInputEffect *fx = 0;
    HRESULT hr;
    int h;
    if (pc_xpad_in(e->slot)) return pc_xpad_ffb_create(e);
    if (e->slot >= 0 && e->slot < PLAT_JOY_SLOTS_MAX && g_slot[e->slot].sim) {
        static const char *const types[5] = {"periodic", "constant force", "friction", "damper", "spring"};
        if (!g_slot[e->slot].prepared) return -1;
        pc_log("rfpc: JOY%d force feedback: %s effect on %s made (the test words' device \"%s\")%s", e->slot + 1,
               e->type >= 0 && e->type < 5 ? types[e->type] : "?", e->axis[0] < PLAT_JOY_AXES ? k_axis_name[e->axis[0]] : "actuator",
               g_slot[e->slot].di_name,
               e->type == PLAT_FFB_PERIODIC && g_slot[e->slot].sine_only && port_on(PORT_WHEEL_FIRMWARE) ? ", as a sine (its firmware's: ~Wheel Firmware Fixes)"
               : e->type == PLAT_FFB_PERIODIC                                                         ? ", its waveform the game's"
                                                                                                      : "");
        return SIM_FX_BASE + (g_jsim.fx++ % 1000);
    }
    if (!sl || !sl->prepared) return -1;
    for (h = 0; h < FX_MAX && g_fx[h].e; h++) {
    }
    if (h == FX_MAX) return -1;
    g = fx_params(sl, e, &p);
    if (!g) return -1;
    hr = IDirectInputDevice8_CreateEffect(sl->dev, g, &p.eff, &fx, 0);
    if ((FAILED(hr) || !fx) && e->type == PLAT_FFB_PERIODIC && g != &GUID_Sine && port_on(PORT_WHEEL_FIRMWARE)) {
        /* a waveform the device refuses (a firmware that plays only sines, Linux's universal-pidff's "periodic as sine
           only"): the same effect as a sine, and every periodic effect of the device a sine from now on */
        pc_log("rfpc: JOY%d force feedback: a periodic effect of waveform %d refused (0x%08lx): made as a sine, and the device's others too "
               "(~Wheel Firmware Fixes)",
               e->slot + 1, e->wave, (unsigned long)hr);
        sl->sine_only = 1;
        fx = 0;
        g = &GUID_Sine;
        hr = IDirectInputDevice8_CreateEffect(sl->dev, g, &p.eff, &fx, 0);
    }
    g_ffb_hr = (LONG)hr;
    {
        static const char *const types[5] = {"periodic", "constant force", "friction", "damper", "spring"};
        char axes[120] = "";
        int k;
        for (k = 0; k < (int)p.eff.cAxes; k++)
            snprintf(axes + strlen(axes), sizeof(axes) - strlen(axes), "%s%s %ld", k ? ", " : "",
                     e->axis[k] < PLAT_JOY_AXES ? k_axis_name[e->axis[k]] : "actuator", (long)p.dir[k]);
        if (FAILED(hr) || !fx) {
            pc_log("rfpc: JOY%d force feedback: %s effect on %s not made (0x%08lx)", e->slot + 1,
                   e->type >= 0 && e->type < 5 ? types[e->type] : "?", axes, (unsigned long)hr);
            return -1;
        }
        pc_log("rfpc: JOY%d force feedback: %s effect on %s made (%s)", e->slot + 1, e->type >= 0 && e->type < 5 ? types[e->type] : "?", axes,
               hr == DI_DOWNLOADSKIPPED ? "not downloaded: the device is not acquired" : "downloaded");
    }
    g_fx[h].e = fx;
    g_fx[h].slot = e->slot;
    g_fx[h].type = e->type;
    g_fx[h].refused = 0;
    return h;
}

static IDirectInputEffect *fx_of(int handle) {
    return handle >= 0 && handle < FX_MAX ? g_fx[handle].e : 0;
}

/* The game's update: the type's own parameters (and the direction of the constant force, the jolt), without restarting
   the effect (DIEP_NORESTART: a driver that cannot change them while the effect plays refuses, as for the game). */
int plat_ffb_update(int handle, const PlatFfbEffect *e) {
    IDirectInputEffect *fx = fx_of(handle);
    FxParams p;
    DWORD flags = DIEP_TYPESPECIFICPARAMS | DIEP_NORESTART;
    HRESULT hr;
    if (pc_xpad_ffb_handle(handle)) return pc_xpad_ffb_update(handle, e);
    if (handle >= SIM_FX_BASE && handle < SIM_FX_BASE + 1000) return 0;
    if (!fx) return -1;
    fx_params(&g_slot[g_fx[handle].slot], e, &p);
    if (e->type == PLAT_FFB_CONSTANT) flags |= DIEP_DIRECTION;
    hr = IDirectInputEffect_SetParameters(fx, &p.eff, flags);
    g_ffb_hr = (LONG)hr;
    if (FAILED(hr)) {
        if (!g_fx[handle].refused)
            pc_log("rfpc: JOY%d force feedback: an update of an effect of type %d refused (0x%08lx; logged once)", g_fx[handle].slot + 1, e->type,
                   (unsigned long)hr);
        g_fx[handle].refused = 1;
        return -1;
    }
    return 0;
}

int plat_ffb_start(int handle, int iterations) {
    IDirectInputEffect *fx = fx_of(handle);
    if (pc_xpad_ffb_handle(handle)) return pc_xpad_ffb_start(handle, iterations);
    if (handle >= SIM_FX_BASE && handle < SIM_FX_BASE + 1000) return 0;
    if (!fx) return -1;
    return SUCCEEDED(IDirectInputEffect_Start(fx, iterations <= 0 ? INFINITE : (DWORD)iterations, 0)) ? 0 : -1;
}

void plat_ffb_stop(int handle) {
    IDirectInputEffect *fx = fx_of(handle);
    if (pc_xpad_ffb_handle(handle)) pc_xpad_ffb_stop(handle);
    if (fx) IDirectInputEffect_Stop(fx);
}

void plat_ffb_free(int handle) {
    IDirectInputEffect *fx = fx_of(handle);
    if (pc_xpad_ffb_handle(handle)) pc_xpad_ffb_free(handle);
    if (!fx) return;
    IDirectInputEffect_Stop(fx);
    IDirectInputEffect_Unload(fx);
    IDirectInputEffect_Release(fx);
    memset(&g_fx[handle], 0, sizeof(g_fx[handle]));
}

void plat_ffb_release(int slot) {
    int h;
    for (h = 0; h < FX_MAX; h++) {
        if (g_fx[h].e && g_fx[h].slot == slot) plat_ffb_free(h);
    }
    if (slot >= 0 && slot < PLAT_JOY_SLOTS_MAX) g_slot[slot].prepared = 0;
    pc_xpad_ffb_release(slot);
}

long plat_ffb_last_result(void) {
    return (long)g_ffb_hr;
}

int plat_ffb_device_info(int slot, PlatFfbDeviceInfo *out) {
    const Slot *sl;
    memset(out, 0, sizeof(*out));
    out->gain_asked = -1;
    if (slot < 0 || slot >= PLAT_JOY_SLOTS_MAX) return 0;
    AcquireSRWLockShared(&g_joy_lock);
    sl = &g_slot[slot];
    if (!(sl->dev || sl->sim) || !sl->info.ffb) {
        ReleaseSRWLockShared(&g_joy_lock);
        return 0;
    }
    out->gain_asked = sl->prepared ? sl->gain_asked : -1;
    out->gain_taken = sl->gain_taken;
    out->fx_gain = (int)sl->fx_gain;
    out->sine_only = sl->sine_only;
    out->test_device = sl->sim != 0;
    if (sl->model) {
        snprintf(out->model, sizeof(out->model), "%s", sl->model->name);
        snprintf(out->maker, sizeof(out->maker), "%s", sl->model->maker);
        snprintf(out->drive, sizeof(out->drive), "%s", orf_drive_text(sl->model->drive));
        out->peak_nm = (float)sl->model->peak;
        out->rot_min = (float)sl->model->rot_min;
        out->rot_max = (float)sl->model->rot_max;
        out->rot_default = (float)sl->model->rot_default;
    }
    ReleaseSRWLockShared(&g_joy_lock);
    return 1;
}

/* The pause (sub_4AA060): the actuators off, the effects keep running, no force comes out; on again at the end. */
void plat_ffb_actuators(int slot, int on) {
    Slot *sl = ffb_slot(slot);
    if (pc_xpad_in(slot)) pc_xpad_ffb_actuators(slot, on);
    if (sl && sl->info.ffb) IDirectInputDevice8_SendForceFeedbackCommand(sl->dev, on ? DISFFC_SETACTUATORSON : DISFFC_SETACTUATORSOFF);
}

/* The G27's rev lights (sub_4A4B90): the escape the game sends to Logitech's driver, command 0 with a block of 20 bytes:
   its size, version 1, the engine's rpm, the rpm where the first light comes on, the rpm where all are lit. */
void plat_ffb_leds(int slot, float rpm, float rpm_first, float rpm_red) {
    Slot *sl = ffb_slot(slot);
    struct {
        DWORD size, version;
        float rpm, first, red;
    } data;
    DIEFFESCAPE esc;
    HRESULT hr;
    if (!sl || !sl->g27) return;
    data.size = sizeof(data);
    data.version = 1;
    data.rpm = rpm;
    data.first = rpm_first;
    data.red = rpm_red;
    memset(&esc, 0, sizeof(esc));
    esc.dwSize = sizeof(esc);
    esc.dwCommand = 0;
    esc.lpvInBuffer = &data;
    esc.cbInBuffer = sizeof(data);
    hr = IDirectInputDevice8_Escape(sl->dev, &esc);
    if (FAILED(hr) && !sl->led_failed) {
        sl->led_failed = 1;
        pc_log("rfpc: JOY%d: the G27's lights refused by the driver (0x%08lx; logged once)", slot + 1, (unsigned long)hr);
    }
}

/* ---- the game's window and keyboard ---- */

/* The game's rule (sub_4A8140; spec_finitions_pc 2.4): exclusive with the flags' 2, else non-exclusive; foreground when
   the flags' 1 differs from the game's WindowedMode (Config.ini, the kind of its window: byte_AAD7A8), background
   otherwise; the Windows key blocked without the flags' 4; refused, foreground and background the other way round
   once. The PC's window stands for WindowedMode: 1 while it is a window, 0 in full screen. */
static void kbd_open(void) {
    static const DWORD k_side[2] = {DISCL_FOREGROUND, DISCL_BACKGROUND};
    DWORD rest = ((g_kbd_flags & 2) ? DISCL_EXCLUSIVE : DISCL_NONEXCLUSIVE) | ((g_kbd_flags & 4) ? 0 : DISCL_NOWINKEY);
    int windowed = pc_window_windowed();
    int side = windowed != (g_kbd_flags & 1) ? 0 : 1;
    HRESULT hr;
    if (g_kbd) {
        IDirectInputDevice8_Unacquire(g_kbd);
        IDirectInputDevice8_Release(g_kbd);
        g_kbd = 0;
    }
    g_kbd_ok = 0;
    if (!g_di || !g_game_hwnd) return;
    if (FAILED(IDirectInput8_CreateDevice(g_di, &GUID_SysKeyboard, &g_kbd, 0)) || !g_kbd) {
        g_kbd = 0;
        pc_log("rfpc: keyboard: no DirectInput keyboard: SDL's keys");
        return;
    }
    IDirectInputDevice8_SetDataFormat(g_kbd, &c_dfDIKeyboard);
    hr = IDirectInputDevice8_SetCooperativeLevel(g_kbd, g_game_hwnd, k_side[side] | rest);
    if (FAILED(hr)) {
        /* The game's retry: foreground and background the other way round. */
        side = !side;
        hr = IDirectInputDevice8_SetCooperativeLevel(g_kbd, g_game_hwnd, k_side[side] | rest);
    }
    if (FAILED(hr)) {
        pc_log("rfpc: keyboard: cooperative level refused (0x%08lx): SDL's keys", (unsigned long)hr);
        IDirectInputDevice8_Release(g_kbd);
        g_kbd = 0;
        return;
    }
    IDirectInputDevice8_Acquire(g_kbd);
    g_kbd_ok = 1;
    pc_log("rfpc: keyboard: DirectInput, Keyboard Flags %d (%s): %s, %s, the Windows key %s", g_kbd_flags, windowed ? "a window" : "full screen",
           side ? "background" : "foreground", (g_kbd_flags & 2) ? "exclusive" : "non-exclusive",
           (g_kbd_flags & 4) ? "allowed" : "blocked while the game is in front");
}

/* The game opens its devices once its window exists (HWInput::Setup after VidMan::Enter, sub_463840), on that window:
   so does the PC with a window (plat_start opens them only without one, Headless). */
void pc_joy_window(void *hwnd) {
    int s;
    g_game_hwnd = (HWND)hwnd;
    pc_joy_start();
    if (!g_game_hwnd) return;
    /* The slots opened before the window take it as their cooperative window, as the game's own. */
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        Slot *sl = &g_slot[s];
        if (!sl->dev) continue;
        IDirectInputDevice8_Unacquire(sl->dev);
        IDirectInputDevice8_SetCooperativeLevel(sl->dev, g_game_hwnd, DISCL_EXCLUSIVE | DISCL_BACKGROUND);
        IDirectInputDevice8_Acquire(sl->dev);
    }
    kbd_open();
}

void plat_keyboard_flags(int flags) {
    if (flags < 0) flags = 0;
    if (flags > 7) flags = 7;
    if (flags == g_kbd_flags && (g_kbd_ok || !g_game_hwnd)) return;
    g_kbd_flags = flags;
    kbd_open();
}

int pc_kbd_read(unsigned char keys[256]) {
    unsigned char buf[256];
    int k;
    if (!g_kbd_ok) return 0;
    if (FAILED(IDirectInputDevice8_GetDeviceState(g_kbd, sizeof(buf), buf))) {
        /* Acquired again at once (sub_4A5920), then read. */
        IDirectInputDevice8_Acquire(g_kbd);
        if (FAILED(IDirectInputDevice8_GetDeviceState(g_kbd, sizeof(buf), buf))) memset(buf, 0, sizeof(buf));
    }
    for (k = 0; k < 256; k++) keys[k] = (unsigned char)((buf[k] & 0x80) != 0);
    return 1;
}

/* ---- the end ---- */

void pc_joy_shutdown(void) {
    int h, s;
    if (g_kbd) {
        IDirectInputDevice8_Unacquire(g_kbd);
        IDirectInputDevice8_Release(g_kbd);
        g_kbd = 0;
        g_kbd_ok = 0;
    }
    for (h = 0; h < FX_MAX; h++) plat_ffb_free(h);
    /* Under the slots' lock: the input thread of Fixed Rate Inputs may be sampling (it finds no slot from now on). */
    AcquireSRWLockExclusive(&g_joy_lock);
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) slot_close(&g_slot[s]);
    ReleaseSRWLockExclusive(&g_joy_lock);
    pc_xpad_shutdown();
    if (g_di) IDirectInput8_Release(g_di);
    g_di = 0;
    if (g_hwnd) DestroyWindow(g_hwnd);
    g_hwnd = 0;
}

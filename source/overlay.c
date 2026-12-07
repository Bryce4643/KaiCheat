// SPDX-License-Identifier: GPL-2.0-only
// The in-game menu, drawn into the game's own frames through NVN.
//
// Games get NVN's functions from nvnBootstrapLoader("nvnDeviceGetProcAddress")
// and then from nvnDeviceGetProcAddress. KaiCheat redirects the game's import
// of nvnBootstrapLoader and hands out wrappers for a few functions:
//  - nvnDeviceInitialize: to learn the device;
//  - nvnWindowBuilderSetTextures / nvnWindowInitialize / nvnWindowSetCrop:
//    to learn the textures of each window and the part of them shown;
//  - nvnQueuePresentTexture: before a frame is presented, while the menu or
//    a notice is up, it copies the panel (drawn by the CPU into GPU-visible
//    memory) over the corner of the texture, on the game's queue.
// A buffer-to-texture copy needs no shaders, pipelines or descriptors, which
// keeps this independent of how the game renders.
//
// NVN declarations follow the reconstructed nvn.h in open-ead/nnheaders
// (MIT, Copyright (c) 2020 h1k421).
#include "kc.h"
#include "modules.h"
#include "ui.h"

typedef void (*NvnGenericFn)(void);
typedef NvnGenericFn (*NvnBootstrapLoaderFn)(const char*);
typedef NvnGenericFn (*NvnGetProcAddressFn)(const void* device, const char* name);
typedef u8 (*NvnDeviceInitializeFn)(void* device, const void* builder);
typedef void (*NvnDeviceGetIntegerFn)(const void* device, int info, int* out);
typedef int (*NvnDeviceGetWindowOriginModeFn)(const void* device);
// NVNwindowOriginMode: with LOWER_LEFT (NVN's default) the first row of a
// presented texture is the bottom of the screen.
#define NVN_WINDOW_ORIGIN_MODE_LOWER_LEFT 0
#define NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT 1
typedef void (*NvnQueuePresentTextureFn)(void* queue, void* window, int index);
typedef void (*NvnQueueSubmitCommandsFn)(void* queue, int count, const u64* handles);
typedef void (*NvnWindowBuilderSetTexturesFn)(void* builder, int count, void* const* textures);
typedef u8 (*NvnWindowInitializeFn)(void* window, const void* builder);
typedef void (*NvnWindowSetCropFn)(void* window, int x, int y, int w, int h);
typedef void (*NvnWindowSetPresentIntervalFn)(void* window, int interval);
typedef int (*NvnWindowGetPresentIntervalFn)(const void* window);
typedef void (*NvnMemoryPoolBuilderSetDefaultsFn)(void* builder);
typedef void (*NvnMemoryPoolBuilderSetDeviceFn)(void* builder, void* device);
typedef void (*NvnMemoryPoolBuilderSetStorageFn)(void* builder, void* memory, size_t size);
typedef void (*NvnMemoryPoolBuilderSetFlagsFn)(void* builder, int flags);
typedef u8 (*NvnMemoryPoolInitializeFn)(void* pool, const void* builder);
typedef u64 (*NvnMemoryPoolGetBufferAddressFn)(const void* pool);
typedef u8 (*NvnCommandBufferInitializeFn)(void* cmd, void* device);
typedef void (*NvnCommandBufferAddCommandMemoryFn)(void* cmd, const void* pool, ptrdiff_t offset, size_t size);
typedef void (*NvnCommandBufferAddControlMemoryFn)(void* cmd, void* memory, size_t size);
typedef void (*NvnCommandBufferBeginRecordingFn)(void* cmd);
typedef u64 (*NvnCommandBufferEndRecordingFn)(void* cmd);
typedef struct {
    int x, y, z, width, height, depth;
} NvnCopyRegion;
typedef void (*NvnCommandBufferCopyBufferToTextureFn)(void* cmd, u64 src, const void* texture,
                                                      const void* view, const NvnCopyRegion* region,
                                                      int flags);
typedef int (*NvnTextureGetIntFn)(const void* texture);

enum {
    NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED = 0x2,
    NVN_MEMORY_POOL_FLAGS_GPU_CACHED = 0x20,
    NVN_DEVICE_INFO_COMMAND_BUFFER_COMMAND_ALIGNMENT = 0x13,
    NVN_DEVICE_INFO_COMMAND_BUFFER_CONTROL_ALIGNMENT = 0x14,
    NVN_DEVICE_INFO_COMMAND_BUFFER_MIN_COMMAND_SIZE = 0x15,
    NVN_DEVICE_INFO_COMMAND_BUFFER_MIN_CONTROL_SIZE = 0x16,
    NVN_FORMAT_RGBA8 = 0x25,
    NVN_FORMAT_RGBX8_SRGB = 0x37,
    NVN_FORMAT_RGBA8_SRGB = 0x38,
    NVN_FORMAT_RGB10A2 = 0x3D,
    NVN_FORMAT_RGBX8 = 0x6D,
    NVN_FORMAT_BGRX8 = 0x99,
    NVN_FORMAT_BGRA8 = 0x9A,
    NVN_FORMAT_BGRX8_SRGB = 0x9B,
    NVN_FORMAT_BGRA8_SRGB = 0x9C,
};

// The SDK's NVN entry and allocator, bound by rtld. Weak: missing ones turn
// the overlay off.
extern NvnGenericFn kcRealBootstrapLoader(const char* name) __asm__("nvnBootstrapLoader")
    __attribute__((weak, visibility("default")));
extern void* kcGameAlignedAlloc(size_t alignment, size_t size) __asm__("aligned_alloc")
    __attribute__((weak, visibility("default")));
extern void* kcGameMemalign(size_t alignment, size_t size) __asm__("memalign")
    __attribute__((weak, visibility("default")));

// ------------------------------------------------------------- tracking

#define MAX_TEXTURES 8
#define MAX_TRACKED 4

typedef struct {
    const void* key; ///< The builder or the window.
    int count;
    void* textures[MAX_TEXTURES];
    bool has_crop;
    int crop[4];
} TextureSet;

static TextureSet g_builders[MAX_TRACKED];
static TextureSet g_windows[MAX_TRACKED];
static u32 g_builder_next, g_window_next;
static u32 g_lock;

static void lock(void) {
    kcLock(&g_lock);
}

static void unlock(void) {
    kcUnlock(&g_lock);
}

static TextureSet* findSet(TextureSet* sets, const void* key) {
    for (u32 i = 0; i < MAX_TRACKED; i++)
        if (sets[i].key == key)
            return &sets[i];
    return NULL;
}

static TextureSet* claimSet(TextureSet* sets, u32* next, const void* key) {
    TextureSet* s = findSet(sets, key);
    if (!s) {
        s = &sets[*next];
        *next = (*next + 1) % MAX_TRACKED;
    }
    memset(s, 0, sizeof(*s));
    s->key = key;
    return s;
}

// ---------------------------------------------------------------- state

static struct {
    NvnGetProcAddressFn get_proc;
    NvnDeviceInitializeFn device_initialize;
    NvnQueuePresentTextureFn present;
    NvnWindowBuilderSetTexturesFn builder_set_textures;
    NvnWindowInitializeFn window_initialize;
    NvnWindowSetCropFn window_set_crop;
    NvnWindowSetPresentIntervalFn window_set_interval;
    NvnWindowSetPresentIntervalFn builder_set_interval;
} g_real;

static struct {
    NvnDeviceGetIntegerFn device_get_integer;
    NvnQueueSubmitCommandsFn submit;
    NvnMemoryPoolBuilderSetDefaultsFn pool_builder_defaults;
    NvnMemoryPoolBuilderSetDeviceFn pool_builder_device;
    NvnMemoryPoolBuilderSetStorageFn pool_builder_storage;
    NvnMemoryPoolBuilderSetFlagsFn pool_builder_flags;
    NvnMemoryPoolInitializeFn pool_initialize;
    NvnMemoryPoolGetBufferAddressFn pool_address;
    NvnCommandBufferInitializeFn cmd_initialize;
    NvnCommandBufferAddCommandMemoryFn cmd_add_command;
    NvnCommandBufferAddControlMemoryFn cmd_add_control;
    NvnCommandBufferBeginRecordingFn cmd_begin;
    NvnCommandBufferEndRecordingFn cmd_end;
    NvnCommandBufferCopyBufferToTextureFn copy_buffer_to_texture;
    NvnTextureGetIntFn texture_width;
    NvnTextureGetIntFn texture_height;
    NvnTextureGetIntFn texture_format;
    NvnWindowGetPresentIntervalFn window_get_interval; ///< Optional.
} g_fn;

#define RING 8
/// Corner rows go through slots of their own (see addPanel): at most this
/// many from each edge.
#define MAX_CORNER_ROWS 16
#define PANEL_AREA (KC_UI_PANEL_MAX_BYTES + 2 * MAX_CORNER_ROWS * (size_t)704 * 4)
#define FPS_AREA ((KC_UI_FPS_MAX_BYTES + 2 * MAX_CORNER_ROWS * (size_t)480 * 4 + 0xFFF) & ~(size_t)0xFFF)
#define STAGING_MAX (PANEL_AREA + FPS_AREA)
#define MAX_COPIES 96
#define FALLBACK_POOL_SIZE 0x130000

// NVN objects: generous sizes, as their layout belongs to the SDK.
static u8 g_pool_builder[0x100] __attribute__((aligned(16)));
static u8 g_pool[0x400] __attribute__((aligned(16)));
static u8 g_cmd[0x400] __attribute__((aligned(16)));
static u8 g_control[RING][0x1000] __attribute__((aligned(16)));
static u8 g_fallback_pool[FALLBACK_POOL_SIZE] __attribute__((aligned(0x1000)));

static void* volatile g_device;
static volatile u64 g_present_tick;
static volatile u32 g_present_count;

// The frame rate: presents per second, measured over half seconds.
static u64 g_fps_start;
static u32 g_fps_frames;
static volatile u32 g_fps_x10;
/// The last present interval the game set (1: every refresh, 2: every
/// other, ...), or 0 if it set none.
static volatile int g_present_interval;
/// Force 60 FPS: the present interval KaiCheat imposes (0: the game's).
static volatile int g_forced_interval;
/// What KaiCheat last set itself, and on which window.
static void* g_applied_window;
static int g_applied_interval;
/// The interval the window had before KaiCheat forced one.
static int g_original_interval;

static struct {
    bool initialized;
    bool failed;
    u8* memory;
    u32* scratch; ///< Where panels are drawn: ordinary (cached) memory.
    size_t memory_size;
    u64 gpu_address;
    size_t command_chunk;
    size_t control_chunk;
    size_t staging_offset;
    size_t staging_size;
    u32 frame;
    // What the staging buffer holds now.
    KcUiMode drawn_mode;
    u32 drawn_version;
    u32 drawn_w, drawn_h, drawn_size;
    int drawn_format;
    bool drawn_flip_x, drawn_flip_y;
    // What the frame rate staging buffer holds.
    KcFpsInfo fps_info;
    u32 fps_w, fps_h, fps_size;
    int fps_format;
    bool fps_flip_x, fps_flip_y;
    int origin_mode; ///< NVN_WINDOW_ORIGIN_MODE_*, or -1 if NVN did not say.
    bool logged_texture, logged_format;
} g_ovl;

bool kcOverlayAvailable(void) {
    return g_device && !g_ovl.failed && g_present_count > 0 &&
           kcNowTicks() - g_present_tick < kcMsToTicks(1000);
}

// ------------------------------------------------------------- the hooks

static NvnGenericFn wrap(const char* name, NvnGenericFn real);

static NvnGenericFn hkBootstrapLoader(const char* name) {
    return wrap(name, kcRealBootstrapLoader(name));
}

static NvnGenericFn hkGetProcAddress(const void* device, const char* name) {
    return wrap(name, g_real.get_proc ? g_real.get_proc(device, name) : NULL);
}

static u8 hkDeviceInitialize(void* device, const void* builder) {
    const u8 ok = g_real.device_initialize(device, builder);
    if (ok) {
        g_device = device;
        kcLog("NVN device initialized at %p", device);
    }
    return ok;
}

static void hkWindowBuilderSetTextures(void* builder, int count, void* const* textures) {
    lock();
    TextureSet* s = claimSet(g_builders, &g_builder_next, builder);
    s->count = count < MAX_TEXTURES ? count : MAX_TEXTURES;
    for (int i = 0; i < s->count && textures; i++)
        s->textures[i] = textures[i];
    unlock();
    g_real.builder_set_textures(builder, count, textures);
}

static u8 hkWindowInitialize(void* window, const void* builder) {
    const u8 ok = g_real.window_initialize(window, builder);
    if (ok) {
        lock();
        TextureSet* b = findSet(g_builders, builder);
        if (b) {
            TextureSet copy = *b;
            TextureSet* w = claimSet(g_windows, &g_window_next, window);
            *w = copy;
            w->key = window;
            w->has_crop = false;
        }
        unlock();
        kcLog("NVN window %p: %d textures", window, b ? b->count : -1);
    }
    return ok;
}

static void hkWindowSetCrop(void* window, int x, int y, int w, int h) {
    lock();
    TextureSet* s = findSet(g_windows, window);
    if (s) {
        s->has_crop = w > 0 && h > 0;
        s->crop[0] = x;
        s->crop[1] = y;
        s->crop[2] = w;
        s->crop[3] = h;
    }
    unlock();
    g_real.window_set_crop(window, x, y, w, h);
}

static void drawOverlay(void* queue, void* window, int index);

void kcOverlaySetForcedInterval(int interval) {
    g_forced_interval = interval;
}

int kcOverlayForcedInterval(void) {
    return g_forced_interval;
}

static void hkWindowSetPresentInterval(void* window, int interval) {
    if (interval != g_present_interval)
        kcLog("game sets present interval %d (window %p)%s", interval, window,
              g_forced_interval ? "; KaiCheat keeps its own" : "");
    g_present_interval = interval;
    const int forced = g_forced_interval;
    g_real.window_set_interval(window, forced ? forced : interval);
    g_applied_window = window;
    g_applied_interval = forced ? forced : interval;
}

static void hkWindowBuilderSetPresentInterval(void* builder, int interval) {
    if (interval != g_present_interval)
        kcLog("game sets present interval %d (window builder)", interval);
    g_present_interval = interval;
    const int forced = g_forced_interval;
    g_real.builder_set_interval(builder, forced ? forced : interval);
}

static NvnGenericFn realProc(const char* name) {
    if (!g_real.get_proc)
        g_real.get_proc = (NvnGetProcAddressFn)kcRealBootstrapLoader("nvnDeviceGetProcAddress");
    return g_real.get_proc && g_device ? g_real.get_proc(g_device, name) : NULL;
}

/// Applies or lifts Force 60 FPS on the window being presented.
static void forceInterval(void* window) {
    const int forced = g_forced_interval;
    if (forced > 0) {
        if (window == g_applied_window && g_applied_interval == forced)
            return;
        if (!g_real.window_set_interval)
            g_real.window_set_interval =
                (NvnWindowSetPresentIntervalFn)realProc("nvnWindowSetPresentInterval");
        if (!g_fn.window_get_interval)
            g_fn.window_get_interval =
                (NvnWindowGetPresentIntervalFn)realProc("nvnWindowGetPresentInterval");
        if (!g_real.window_set_interval)
            return;
        g_original_interval = g_fn.window_get_interval ? g_fn.window_get_interval(window)
                                                       : g_present_interval;
        g_real.window_set_interval(window, forced);
        kcLog("present interval forced to %d (was %d)", forced, g_original_interval);
    } else {
        // Lifted: give the window back what the game wants.
        if (window != g_applied_window || !g_real.window_set_interval)
            return;
        const int want = g_present_interval > 0 ? g_present_interval : g_original_interval;
        if (want <= 0 || g_applied_interval == want)
            return;
        g_real.window_set_interval(window, want);
        kcLog("present interval back to %d", want);
        g_applied_interval = want;
        return;
    }
    g_applied_window = window;
    g_applied_interval = forced;
}

static void countFrame(u64 now) {
    if (!g_fps_start)
        g_fps_start = now;
    g_fps_frames++;
    const u64 elapsed = now - g_fps_start;
    if (elapsed >= kcMsToTicks(500)) {
        g_fps_x10 = (u32)((u64)g_fps_frames * 10 * kcMsToTicks(1000) / elapsed);
        g_fps_frames = 0;
        g_fps_start = now;
    }
}

static void hkPresent(void* queue, void* window, int index) {
    const u64 now = kcNowTicks();
    g_present_tick = now;
    g_present_count++;
    countFrame(now);
    if (g_forced_interval || g_applied_window == window)
        forceInterval(window);
    if (kcUiMode() != KcUiMode_None || g_kcUi.fps_shown)
        drawOverlay(queue, window, index);
    g_real.present(queue, window, index);
}

static NvnGenericFn wrap(const char* name, NvnGenericFn real) {
    if (!real || !name)
        return real;
    if (!kcStrcmp(name, "nvnDeviceGetProcAddress")) {
        g_real.get_proc = (NvnGetProcAddressFn)real;
        return (NvnGenericFn)hkGetProcAddress;
    }
    if (!kcStrcmp(name, "nvnDeviceInitialize")) {
        g_real.device_initialize = (NvnDeviceInitializeFn)real;
        return (NvnGenericFn)hkDeviceInitialize;
    }
    if (!kcStrcmp(name, "nvnQueuePresentTexture")) {
        g_real.present = (NvnQueuePresentTextureFn)real;
        return (NvnGenericFn)hkPresent;
    }
    if (!kcStrcmp(name, "nvnWindowBuilderSetTextures")) {
        g_real.builder_set_textures = (NvnWindowBuilderSetTexturesFn)real;
        return (NvnGenericFn)hkWindowBuilderSetTextures;
    }
    if (!kcStrcmp(name, "nvnWindowInitialize")) {
        g_real.window_initialize = (NvnWindowInitializeFn)real;
        return (NvnGenericFn)hkWindowInitialize;
    }
    if (!kcStrcmp(name, "nvnWindowSetPresentInterval")) {
        g_real.window_set_interval = (NvnWindowSetPresentIntervalFn)real;
        return (NvnGenericFn)hkWindowSetPresentInterval;
    }
    if (!kcStrcmp(name, "nvnWindowBuilderSetPresentInterval")) {
        g_real.builder_set_interval = (NvnWindowSetPresentIntervalFn)real;
        return (NvnGenericFn)hkWindowBuilderSetPresentInterval;
    }
    if (!kcStrcmp(name, "nvnWindowSetCrop")) {
        g_real.window_set_crop = (NvnWindowSetCropFn)real;
        return (NvnGenericFn)hkWindowSetCrop;
    }
    return real;
}

static u32 g_hooked;

void kcOverlayHook(const KcModule* module) {
    if (!kcRealBootstrapLoader)
        return;
    KcImportHook hook = {"nvnBootstrapLoader", (u64)(uintptr_t)hkBootstrapLoader, 0};
    kcModulePatchImports(module, &hook, 1);
    g_hooked += hook.patched;
}

u32 kcOverlayHookedCount(void) {
    return g_hooked;
}

void kcOverlayLogState(void) {
    kcLog("overlay: device %p, presents %u, initialized %d, failed %d", g_device,
          g_present_count, g_ovl.initialized, g_ovl.failed);
    kcLog("frame rate %u.%u FPS, present interval %d", g_fps_x10 / 10, g_fps_x10 % 10,
          g_present_interval);
}

// -------------------------------------------------------------- drawing

static size_t alignUp(size_t v, size_t a) {
    return (v + a - 1) & ~(a - 1);
}

#define LOAD(field, name)                                                  \
    do {                                                                   \
        g_fn.field = (void*)g_real.get_proc(device, name);                 \
        if (!g_fn.field) {                                                 \
            kcLog("overlay: NVN has no %s", name);                         \
            return false;                                                  \
        }                                                                  \
    } while (0)

static bool loadFunctions(void* device) {
    if (!g_real.get_proc)
        g_real.get_proc = (NvnGetProcAddressFn)kcRealBootstrapLoader("nvnDeviceGetProcAddress");
    if (!g_real.get_proc)
        return false;
    LOAD(device_get_integer, "nvnDeviceGetInteger");
    LOAD(submit, "nvnQueueSubmitCommands");
    LOAD(pool_builder_defaults, "nvnMemoryPoolBuilderSetDefaults");
    LOAD(pool_builder_device, "nvnMemoryPoolBuilderSetDevice");
    LOAD(pool_builder_storage, "nvnMemoryPoolBuilderSetStorage");
    LOAD(pool_builder_flags, "nvnMemoryPoolBuilderSetFlags");
    LOAD(pool_initialize, "nvnMemoryPoolInitialize");
    LOAD(pool_address, "nvnMemoryPoolGetBufferAddress");
    LOAD(cmd_initialize, "nvnCommandBufferInitialize");
    LOAD(cmd_add_command, "nvnCommandBufferAddCommandMemory");
    LOAD(cmd_add_control, "nvnCommandBufferAddControlMemory");
    LOAD(cmd_begin, "nvnCommandBufferBeginRecording");
    LOAD(cmd_end, "nvnCommandBufferEndRecording");
    LOAD(copy_buffer_to_texture, "nvnCommandBufferCopyBufferToTexture");
    LOAD(texture_width, "nvnTextureGetWidth");
    LOAD(texture_height, "nvnTextureGetHeight");
    LOAD(texture_format, "nvnTextureGetFormat");
    g_fn.window_get_interval =
        (NvnWindowGetPresentIntervalFn)g_real.get_proc(device, "nvnWindowGetPresentInterval");
    // Optional: which way up the game's frames are.
    NvnDeviceGetWindowOriginModeFn get_origin =
        (NvnDeviceGetWindowOriginModeFn)g_real.get_proc(device, "nvnDeviceGetWindowOriginMode");
    g_ovl.origin_mode = get_origin ? get_origin(device) : -1;
    kcLog("overlay: window origin mode %d (0 lower left, 1 upper left, -1 unknown)",
          g_ovl.origin_mode);
    return true;
}

static bool initialize(void) {
    void* device = g_device;
    if (!device || !loadFunctions(device))
        return false;

    int min_command = 0, min_control = 0, command_align = 4, control_align = 8;
    g_fn.device_get_integer(device, NVN_DEVICE_INFO_COMMAND_BUFFER_MIN_COMMAND_SIZE, &min_command);
    g_fn.device_get_integer(device, NVN_DEVICE_INFO_COMMAND_BUFFER_MIN_CONTROL_SIZE, &min_control);
    g_fn.device_get_integer(device, NVN_DEVICE_INFO_COMMAND_BUFFER_COMMAND_ALIGNMENT, &command_align);
    g_fn.device_get_integer(device, NVN_DEVICE_INFO_COMMAND_BUFFER_CONTROL_ALIGNMENT, &control_align);
    kcLog("overlay: command min 0x%x align %d, control min 0x%x align %d", min_command,
          command_align, min_control, control_align);

    // Room for about 100 copies: rounded corners take one per corner row.
    g_ovl.command_chunk = alignUp(min_command > 0x4000 ? (size_t)min_command : 0x4000, 0x1000);
    g_ovl.control_chunk = alignUp(min_control > 0x1000 ? (size_t)min_control : 0x1000, 16);
    if (g_ovl.control_chunk > sizeof(g_control[0]) || g_ovl.command_chunk > 0x40000) {
        kcLog("overlay: NVN wants more command memory than KaiCheat has");
        return false;
    }

    const size_t commands = RING * g_ovl.command_chunk;
    size_t size = alignUp(commands + STAGING_MAX, 0x1000);
    u8* memory = NULL;
    if (kcGameAlignedAlloc)
        memory = kcGameAlignedAlloc(0x1000, size);
    if (!memory && kcGameMemalign)
        memory = kcGameMemalign(0x1000, size);
    if (!memory) {
        memory = g_fallback_pool;
        size = sizeof(g_fallback_pool);
        if (size <= commands + 0x10000) {
            kcLog("overlay: no memory for the panel");
            return false;
        }
        kcLog("overlay: using KaiCheat's own memory (game allocator unavailable)");
    }
    memset(memory, 0, size);
    g_ovl.memory = memory;
    g_ovl.memory_size = size;
    g_ovl.staging_offset = commands;
    g_ovl.staging_size = size - commands;

    g_fn.pool_builder_defaults(g_pool_builder);
    g_fn.pool_builder_device(g_pool_builder, device);
    g_fn.pool_builder_flags(g_pool_builder,
                            NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED | NVN_MEMORY_POOL_FLAGS_GPU_CACHED);
    g_fn.pool_builder_storage(g_pool_builder, memory, size);
    if (!g_fn.pool_initialize(g_pool, g_pool_builder)) {
        kcLog("overlay: memory pool initialization failed");
        return false;
    }
    g_ovl.gpu_address = g_fn.pool_address(g_pool);
    if (!g_fn.cmd_initialize(g_cmd, device)) {
        kcLog("overlay: command buffer initialization failed");
        return false;
    }
    // Drawing blends, which reads pixels: in the pool, uncached for the CPU,
    // every read would stall. Panels are drawn here instead.
    if (kcGameAlignedAlloc)
        g_ovl.scratch = kcGameAlignedAlloc(64, KC_UI_PANEL_MAX_BYTES);
    if (!g_ovl.scratch && kcGameMemalign)
        g_ovl.scratch = kcGameMemalign(64, KC_UI_PANEL_MAX_BYTES);
    if (!g_ovl.scratch)
        kcLog("overlay: no memory to draw in; the menu will be slow");
    kcLog("overlay ready: pool %p size 0x%lx, gpu 0x%lx, drawing at %p", memory, (u64)size,
          g_ovl.gpu_address, g_ovl.scratch);
    return true;
}

static int pixelFormat(int nvn_format) {
    switch (nvn_format) {
        case NVN_FORMAT_RGBA8:
        case NVN_FORMAT_RGBA8_SRGB:
        case NVN_FORMAT_RGBX8_SRGB:
        case NVN_FORMAT_RGBX8:
            return KcPixel_RGBA8;
        case NVN_FORMAT_BGRA8:
        case NVN_FORMAT_BGRA8_SRGB:
        case NVN_FORMAT_BGRX8:
        case NVN_FORMAT_BGRX8_SRGB:
            return KcPixel_BGRA8;
        case NVN_FORMAT_RGB10A2:
            return KcPixel_RGB10A2;
        default:
            return -1;
    }
}

/// A drawn pixel (red in the low byte) in the frame's format.
static u32 toFormat(u32 v, int format) {
    const u32 r = v & 0xFF, g = (v >> 8) & 0xFF, b = (v >> 16) & 0xFF;
    switch (format) {
        case KcPixel_BGRA8:
            return b | g << 8 | r << 16 | 0xFF000000u;
        case KcPixel_RGB10A2:
            return (r << 2 | r >> 6) | (g << 2 | g >> 6) << 10 | (b << 2 | b >> 6) << 20 | 3u << 30;
        default:
            return v | 0xFF000000u;
    }
}

/// How many pixels row k (0: the edge row) of a rounded corner of radius r
/// leaves out: those whose centers are outside the circle.
static u32 cornerInset(u32 k, u32 r) {
    const s64 dy = 2 * (s64)r - 2 * (s64)k - 1;
    for (u32 j = 0; j < r; j++) {
        const s64 dx = 2 * (s64)r - 2 * (s64)j - 1;
        if (dx * dx + dy * dy <= 4 * (s64)r * (s64)r)
            return j;
    }
    return r;
}

/// The radius that fits a w x h panel, and how many rows from each edge its
/// corners take.
static u32 cornerRows(u32 w, u32 h, u32* r) {
    if (2 * *r > w)
        *r = w / 2;
    if (2 * *r > h)
        *r = h / 2;
    u32 edge = 0;
    while (edge < *r && edge < MAX_CORNER_ROWS && cornerInset(edge, *r))
        edge++;
    return edge;
}

/// The bytes a panel needs with its corner slots.
static size_t panelBytes(u32 w, u32 h) {
    return alignUp((size_t)w * h * 4, 256) + 2 * MAX_CORNER_ROWS * alignUp((size_t)w * 4, 256);
}

/// Writes a drawn panel (src, red in the low byte) into the staging buffer
/// in the frame's format and orientation, and its corner rows into their
/// slots after it (see queuePanel). The staging memory is uncached for the
/// CPU, so this only writes to it, once, and never reads it back: drawing
/// happens in src, in ordinary memory.
static void writePanel(const u32* src, u8* staging, u32 w, u32 h, u32 r, int format, bool flip_x,
                       bool flip_y) {
    const u32 edge = cornerRows(w, h, &r);
    const size_t pixels = alignUp((size_t)w * h * 4, 256);
    const size_t slot = alignUp((size_t)w * 4, 256);
    for (u32 y = 0; y < h; y++) {
        const u32* s = src + (size_t)(flip_y ? h - 1 - y : y) * w;
        u32* d = (u32*)(staging + (size_t)y * w * 4);
        for (u32 x = 0; x < w; x++)
            d[x] = toFormat(s[flip_x ? w - 1 - x : x], format);
        if (y < edge || y >= h - edge) {
            const u32 k = y < edge ? y : h - 1 - y;
            const u32 inset = cornerInset(k, r);
            u32* out = (u32*)(staging + pixels + (2 * k + (y < edge ? 0 : 1)) * slot);
            for (u32 x = inset; x < w - inset; x++)
                out[x - inset] = toFormat(s[flip_x ? w - 1 - x : x], format);
        }
    }
}

typedef struct {
    NvnCopyRegion regions[MAX_COPIES];
    u64 sources[MAX_COPIES];
    u32 count;
} Copies;

/// Queues the copy of a w x h panel (at GPU address gpu, written by
/// writePanel; w a multiple of 64) to x, y in the frame, with rounded
/// corners of radius r: each corner row is one narrower copy, from its own
/// slot so that every copy starts 256-byte aligned.
static void queuePanel(Copies* c, u64 gpu, int x, int y, u32 w, u32 h, u32 r) {
    u32 edge = cornerRows(w, h, &r);
    if (c->count + 2 * edge + 1 > MAX_COPIES)
        edge = 0;
    const size_t pixels = alignUp((size_t)w * h * 4, 256);
    const size_t slot = alignUp((size_t)w * 4, 256);
    for (u32 k = 0; k < edge; k++) {
        const u32 inset = cornerInset(k, r);
        const u32 rows[2] = {k, h - 1 - k};
        for (u32 i = 0; i < 2; i++) {
            c->regions[c->count] =
                (NvnCopyRegion){x + (int)inset, y + (int)rows[i], 0, (int)(w - 2 * inset), 1, 1};
            c->sources[c->count++] = gpu + pixels + (2 * k + i) * slot;
        }
    }
    c->regions[c->count] = (NvnCopyRegion){x, y + (int)edge, 0, (int)w, (int)(h - 2 * edge), 1};
    c->sources[c->count++] = gpu + (size_t)edge * w * 4;
}

/// Draws a mode (or with fps, the frame rate counter) and writes it to the
/// staging buffer at cpu.
static void drawPanel(u8* cpu, u32 w, u32 h, u32 r, int format, bool flip_x, bool flip_y, u32 size,
                      KcUiMode mode, const KcFpsInfo* fps) {
    // Without memory of its own, draws in the staging buffer itself: slow.
    static u32 row[704], out[704];
    u32* px = g_ovl.scratch && (size_t)w * h * 4 <= KC_UI_PANEL_MAX_BYTES ? g_ovl.scratch : (u32*)cpu;
    const KcCanvas canvas = {px, w, h, size};
    if (fps)
        kcUiDrawFps(&canvas, fps);
    else
        kcUiDraw(&canvas, mode);
    if (px != (u32*)cpu) {
        writePanel(px, cpu, w, h, r, format, flip_x, flip_y);
        return;
    }
    // In place: flip the rows through a copy of each.
    if (w > KC_ARRAY_SIZE(row))
        return;
    for (u32 a = 0, b = h - 1; flip_y && a < b; a++, b--) {
        u32* ra = px + (size_t)a * w;
        u32* rb = px + (size_t)b * w;
        memcpy(row, ra, w * 4);
        memcpy(ra, rb, w * 4);
        memcpy(rb, row, w * 4);
    }
    for (u32 y = 0; y < h; y++) {
        u32* d = px + (size_t)y * w;
        memcpy(row, d, w * 4);
        for (u32 x = 0; x < w; x++)
            out[x] = toFormat(row[flip_x ? w - 1 - x : x], format);
        memcpy(d, out, w * 4);
    }
    // The corner slots, from the converted rows (already in orientation).
    u32 rr = r;
    const u32 edge = cornerRows(w, h, &rr);
    const size_t pixels = alignUp((size_t)w * h * 4, 256);
    const size_t slot = alignUp((size_t)w * 4, 256);
    for (u32 k = 0; k < edge; k++) {
        const u32 inset = cornerInset(k, rr);
        const u32 rows[2] = {k, h - 1 - k};
        for (u32 i = 0; i < 2; i++)
            memcpy(cpu + pixels + (2 * k + i) * slot, cpu + ((size_t)rows[i] * w + inset) * 4,
                   (size_t)(w - 2 * inset) * 4);
    }
}

static void drawOverlay(void* queue, void* window, int index) {
    if (g_ovl.failed)
        return;
    if (!g_ovl.initialized) {
        if (!initialize()) {
            g_ovl.failed = true;
            kcLog("overlay disabled; hotkeys still work");
            return;
        }
        g_ovl.initialized = true;
    }

    void* texture = NULL;
    int crop[4] = {0, 0, 0, 0};
    bool has_crop = false;
    lock();
    TextureSet* set = findSet(g_windows, window);
    if (set && index >= 0 && index < set->count) {
        texture = set->textures[index];
        has_crop = set->has_crop;
        memcpy(crop, set->crop, sizeof(crop));
    }
    unlock();
    if (!texture) {
        if (!g_ovl.logged_texture) {
            g_ovl.logged_texture = true;
            kcLog("overlay: unknown texture %d of window %p", index, window);
        }
        return;
    }

    const int tex_w = g_fn.texture_width(texture);
    const int tex_h = g_fn.texture_height(texture);
    const int nvn_format = g_fn.texture_format(texture);
    const int format = pixelFormat(nvn_format);
    if (format < 0 || tex_w <= 0 || tex_h <= 0) {
        if (!g_ovl.logged_format) {
            g_ovl.logged_format = true;
            kcLog("overlay: texture format 0x%x (%dx%d) is not supported", nvn_format, tex_w, tex_h);
        }
        return;
    }

    // The part of the texture that is shown.
    int area_x = 0, area_y = 0, area_w = tex_w, area_h = tex_h;
    if (has_crop) {
        area_x = crop[0];
        area_y = crop[1];
        area_w = crop[2];
        area_h = crop[3];
        if (area_x < 0 || area_y < 0 || area_x + area_w > tex_w || area_y + area_h > tex_h) {
            area_x = area_y = 0;
            area_w = tex_w;
            area_h = tex_h;
        }
    }

    // Which way the texture is shown. With NVN's lower-left origin, its first
    // row is the bottom of the screen, so panels are drawn upside down in
    // memory and placed at the texture's end to show upright at the top.
    bool flip_x = false, flip_y = false;
    switch (g_kcConfig.orientation) {
        case KcOrientation_Auto:
            flip_y = g_ovl.origin_mode != NVN_WINDOW_ORIGIN_MODE_UPPER_LEFT;
            break;
        case KcOrientation_FlipY:
            flip_y = true;
            break;
        case KcOrientation_FlipX:
            flip_x = true;
            break;
        case KcOrientation_Rotate180:
            flip_x = flip_y = true;
            break;
        default:
            break;
    }
    flip_x = flip_x != (g_kcConfig.flip_x != 0);
    flip_y = flip_y != (g_kcConfig.flip_y != 0);
    // The large layout for 1080p frames ([menu] scale: 1 small, 2 large).
    const u32 size = g_kcConfig.scale ? (g_kcConfig.scale >= 2 ? 1u : 0u) : (area_h >= 900 ? 1u : 0u);

    static Copies copies;
    copies.count = 0;
    const size_t panel_room = g_ovl.staging_size - FPS_AREA;
    const size_t fps_offset = g_ovl.staging_offset + panel_room;

    // The menu or a notice, at the top left.
    const KcUiMode mode = kcUiMode();
    if (mode != KcUiMode_None) {
        u32 pw = 0, ph = 0;
        int chosen = -1;
        for (int s = (int)size; s >= 0; s--) {
            kcUiPanelSize(mode, (u32)s, &pw, &ph);
            const u32 margin = s ? 18 : 12;
            if (panelBytes(pw, ph) <= panel_room && pw + 2 * margin <= (u32)area_w &&
                ph + 2 * margin <= (u32)area_h) {
                chosen = s;
                break;
            }
        }
        if (chosen >= 0) {
            const u32 margin = chosen ? 18 : 12;
            const int x = flip_x ? area_x + area_w - (int)margin - (int)pw : area_x + (int)margin;
            const int y = flip_y ? area_y + area_h - (int)margin - (int)ph : area_y + (int)margin;
            u8* cpu = g_ovl.memory + g_ovl.staging_offset;
            const u32 version = __atomic_load_n(&g_kcUi.version, __ATOMIC_ACQUIRE);
            if (mode != g_ovl.drawn_mode || version != g_ovl.drawn_version ||
                pw != g_ovl.drawn_w || ph != g_ovl.drawn_h || (u32)chosen != g_ovl.drawn_size ||
                format != g_ovl.drawn_format || flip_x != g_ovl.drawn_flip_x ||
                flip_y != g_ovl.drawn_flip_y) {
                drawPanel(cpu, pw, ph, kcUiPanelRadius(mode, (u32)chosen), format, flip_x, flip_y,
                          (u32)chosen, mode, NULL);
                g_ovl.drawn_mode = mode;
                g_ovl.drawn_version = version;
                g_ovl.drawn_w = pw;
                g_ovl.drawn_h = ph;
                g_ovl.drawn_size = (u32)chosen;
                g_ovl.drawn_format = format;
                g_ovl.drawn_flip_x = flip_x;
                g_ovl.drawn_flip_y = flip_y;
            }
            queuePanel(&copies, g_ovl.gpu_address + g_ovl.staging_offset, x, y, pw, ph,
                       kcUiPanelRadius(mode, (u32)chosen));
        }
    }

    // The frame rate, at the top right.
    if (g_kcUi.fps_shown) {
        int interval = g_present_interval;
        if (g_fn.window_get_interval)
            interval = g_fn.window_get_interval(window);
        const KcFpsInfo info = {g_fps_x10, interval, kcCpuMhz()};
        u32 fw = 0, fh = 0;
        int chosen = -1;
        for (int s = (int)size; s >= 0; s--) {
            kcUiFpsSize(&info, (u32)s, &fw, &fh);
            const u32 margin = s ? 18 : 12;
            if (panelBytes(fw, fh) <= FPS_AREA && fw + 2 * margin <= (u32)area_w &&
                fh + 2 * margin <= (u32)area_h) {
                chosen = s;
                break;
            }
        }
        if (chosen >= 0) {
            const u32 margin = chosen ? 18 : 12;
            const int x = flip_x ? area_x + (int)margin : area_x + area_w - (int)margin - (int)fw;
            const int y = flip_y ? area_y + area_h - (int)margin - (int)fh : area_y + (int)margin;
            u8* cpu = g_ovl.memory + fps_offset;
            if (info.fps_x10 != g_ovl.fps_info.fps_x10 || info.interval != g_ovl.fps_info.interval ||
                info.cpu_mhz != g_ovl.fps_info.cpu_mhz || fw != g_ovl.fps_w || fh != g_ovl.fps_h ||
                (u32)chosen != g_ovl.fps_size || format != g_ovl.fps_format ||
                flip_x != g_ovl.fps_flip_x || flip_y != g_ovl.fps_flip_y) {
                drawPanel(cpu, fw, fh, kcUiFpsRadius((u32)chosen), format, flip_x, flip_y, (u32)chosen,
                          KcUiMode_None, &info);
                g_ovl.fps_info = info;
                g_ovl.fps_w = fw;
                g_ovl.fps_h = fh;
                g_ovl.fps_size = (u32)chosen;
                g_ovl.fps_format = format;
                g_ovl.fps_flip_x = flip_x;
                g_ovl.fps_flip_y = flip_y;
            }
            queuePanel(&copies, g_ovl.gpu_address + fps_offset, x, y, fw, fh, kcUiFpsRadius((u32)chosen));
        }
    }
    if (!copies.count)
        return;

    const u32 slot = g_ovl.frame++ % RING;
    g_fn.cmd_add_command(g_cmd, g_pool, (ptrdiff_t)(slot * g_ovl.command_chunk), g_ovl.command_chunk);
    g_fn.cmd_add_control(g_cmd, g_control[slot], g_ovl.control_chunk);
    g_fn.cmd_begin(g_cmd);
    for (u32 i = 0; i < copies.count; i++)
        g_fn.copy_buffer_to_texture(g_cmd, copies.sources[i], texture, NULL, &copies.regions[i], 0);
    const u64 handle = g_fn.cmd_end(g_cmd);
    g_fn.submit(queue, 1, &handle);
}

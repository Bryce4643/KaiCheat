// SPDX-License-Identifier: GPL-2.0-only
// The cheat menu and hotkeys: state and navigation (KaiCheat's thread) and
// drawing into a pixel buffer (the game's render thread, through overlay.c).
#pragma once
#include "cheats.h"

/// Cheats shown at once in the menu.
#define KC_MENU_LIST_ROWS 9
#define KC_UI_TEXT 96

typedef enum {
    KcUiMode_None,
    KcUiMode_Menu,
    KcUiMode_Toast,
} KcUiMode;

typedef struct {
    volatile bool open;
    volatile u32 cursor;
    volatile u32 scroll;
    volatile u32 version;        ///< Changes whenever what is shown changes.
    volatile u64 toast_until;    ///< Tick until which the toast shows.
    volatile bool fps_shown;     ///< The frame rate counter is on (Y in the menu).
    char toast[KC_UI_TEXT];
    char header[KC_UI_TEXT];       ///< The game's name, or "KaiCheat".
    char status[KC_UI_TEXT];       ///< Shown when there are no cheats.
} KcUi;

extern KcUi g_kcUi;
extern KcCheatList g_kcCheats;

/// Defined in main.c: turns a cheat on or off, restoring its code patches
/// when it goes off.
void kcCheatSetEnabled(u32 index, bool enabled);
/// Defined in main.c: saves toggles.txt.
void kcCheatsSave(void);
/// Defined in main.c: turns Force 60 FPS on or off for this game (saved).
void kcForce60Set(bool on);
/// Defined in main.c: turns the CPU boost on or off for this game (saved).
void kcCpuBoostToggle(void);
/// Defined in overlay.c: the present interval KaiCheat imposes (0: none).
void kcOverlaySetForcedInterval(int interval);
int kcOverlayForcedInterval(void);

/// Handles the buttons for one period. Returns the keys the cheat VM sees:
/// none while the menu is open.
u64 kcUiTick(u64 held);
/// What the overlay should show now.
KcUiMode kcUiMode(void);
void kcUiToast(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// ------------------------------------------------------------- drawing

typedef enum {
    KcPixel_RGBA8,
    KcPixel_BGRA8,
    KcPixel_RGB10A2,
} KcPixelFormat;

/// Pixels in paint.h's order (red in the low byte); overlay.c converts them
/// to the frame's format afterwards. size 0 is for 720p frames, 1 for 1080p.
typedef struct {
    u32* pixels;
    u32 width;
    u32 height;
    u32 size;
} KcCanvas;

/// The largest panel kcUiPanelSize gives, in bytes of pixels.
#define KC_UI_PANEL_MAX_BYTES ((size_t)704 * 600 * 4)
#define KC_UI_FPS_MAX_BYTES ((size_t)480 * 56 * 4)

typedef struct {
    u32 fps_x10;
    int interval; ///< The present interval (0: unknown).
    u32 cpu_mhz;  ///< 0: unknown.
} KcFpsInfo;

/// The size in pixels of what a mode draws.
void kcUiPanelSize(KcUiMode mode, u32 size, u32* w, u32* h);
/// The radius of the panel's corners (overlay.c leaves them out).
u32 kcUiPanelRadius(KcUiMode mode, u32 size);
/// Draws a mode into a canvas of exactly its panel size.
void kcUiDraw(const KcCanvas* canvas, KcUiMode mode);
/// The frame rate counter.
void kcUiFpsSize(const KcFpsInfo* info, u32 size, u32* w, u32* h);
u32 kcUiFpsRadius(u32 size);
void kcUiDrawFps(const KcCanvas* canvas, const KcFpsInfo* info);

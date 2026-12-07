// SPDX-License-Identifier: GPL-2.0-only
// KaiCheat: an in-game cheat engine module for kaiHEN.
//
// Shared declarations. The module runs inside the game's process: it has no
// C library of its own (see util.c) and no libounce process runtime, only
// libounce's IPC helpers and SVC wrappers.
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifndef KC_HOST_TEST
#include <switch.h>
#else
#include "host_shim.h"
#endif

#define KC_HIDDEN __attribute__((visibility("hidden")))
#define KC_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

// ---------------------------------------------------------------- util.c
size_t kcStrlen(const char* s);
int kcStrcmp(const char* a, const char* b);
bool kcStrCaseEqN(const char* a, const char* b, size_t n);
void kcStrlcpy(char* dst, const char* src, size_t cap);
bool kcIsSpace(char c);
int kcHexValue(char c);
int kcVsnprintf(char* out, size_t cap, const char* fmt, va_list ap);
int kcSnprintf(char* out, size_t cap, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
u64 kcTicksToMs(u64 ticks);
u64 kcMsToTicks(u64 ms);
u64 kcNowTicks(void);
/// A lock for short critical sections shared with the game's threads. It
/// sleeps after spinning briefly, so that a higher-priority thread waiting
/// on the same core lets the holder run.
void kcLock(u32* lock);
void kcUnlock(u32* lock);

// ----------------------------------------------------------------- log.c
void kcLog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
/// Writes the buffered lines to the SD card. Call from KaiCheat's thread.
void kcLogFlush(void);
void kcLogSetEnabled(bool enabled);

// ------------------------------------------------------------------ ro.c
/// Opens an ldr:ro session and attaches this process to it.
Result kcRoInit(void);
bool kcRoReady(void);
/// Writes into this process's static code or read-only data through RO.
Result kcRoWriteCode(u64 address, const void* data, u32 size);
/// Opens a HEN homebrew session through RO. The caller closes it.
Result kcRoOpenHen(Service* out);

// -------------------------------------------------------------- clocks.c
/// Opens the CPU clock; with boost, raises it, else puts back a CPU that a
/// boosted game left raised.
void kcClocksStart(bool boost);
void kcCpuBoostSet(bool on);
bool kcCpuBoostOn(void);
/// The CPU clock as last read, in MHz (0: unknown).
u32 kcCpuMhz(void);
/// Every few seconds: reads the clock, and sets the boost again if the
/// system reset it (not if it lowered it below stock).
void kcClocksTick(void);

// ------------------------------------------------------------------ fs.c
typedef void (*KcDirCallback)(const char* name, s64 size, void* ctx);
Result kcFsInit(void);
bool kcFsReady(void);
/// Reads a whole file into buf (at most cap bytes). *out_size gets the size read.
Result kcFsReadFile(const char* path, void* buf, size_t cap, size_t* out_size);
/// Replaces a file with the given bytes.
Result kcFsWriteFile(const char* path, const void* data, size_t size);
/// Writes bytes at an offset of an existing file, growing it.
Result kcFsWriteAt(const char* path, s64 offset, const void* data, size_t size);
Result kcFsCreateFile(const char* path);
Result kcFsDeleteFile(const char* path);
Result kcFsCreateDirectory(const char* path);
/// Calls cb for each file (not directory) in a directory.
Result kcFsListFiles(const char* path, KcDirCallback cb, void* ctx);

// -------------------------------------------------------------- config.c
/// How the game's frames are shown, for drawing the menu the right way up.
typedef enum {
    KcOrientation_Auto,      ///< Ask NVN (lower-left origin: flipped top to bottom).
    KcOrientation_Normal,
    KcOrientation_FlipY,
    KcOrientation_FlipX,
    KcOrientation_Rotate180,
} KcOrientation;

typedef struct {
    bool enabled_by_default;
    u32 interval_ms;
    bool restore_code;
    bool log;
    bool hotkeys;
    bool menu;
    u64 menu_combo;
    int orientation; ///< KcOrientation: how the game's frames are shown.
    int flip_x;      ///< 0 no, 1 yes: mirror left-right, on top of orientation.
    int flip_y;      ///< 0 no, 1 yes: mirror top-bottom, on top of orientation.
    int scale;       ///< 0 auto, else 1..3.
    bool fps_counter; ///< Show the frame rate counter from the start.
    bool hook_input; ///< Read and block input through nn::hid hooks.
} KcConfig;

extern KcConfig g_kcConfig;
void kcConfigDefaults(KcConfig* cfg);
void kcConfigParse(KcConfig* cfg, const char* text, size_t len);
/// Parses "ZL+ZR+DUP" into an Npad button mask. Returns false if any token
/// is unknown or the string is empty.
bool kcParseCombo(const char* s, size_t len, u64* out_mask);
/// Writes a mask as "ZL+ZR+DUP".
void kcFormatCombo(u64 mask, char* out, size_t cap);

// Npad button bits, as nn::hid's NpadButtonSet and Atmosphère's key masks.
enum {
    KC_KEY_A = BIT(0), KC_KEY_B = BIT(1), KC_KEY_X = BIT(2), KC_KEY_Y = BIT(3),
    KC_KEY_LS = BIT(4), KC_KEY_RS = BIT(5), KC_KEY_L = BIT(6), KC_KEY_R = BIT(7),
    KC_KEY_ZL = BIT(8), KC_KEY_ZR = BIT(9), KC_KEY_PLUS = BIT(10), KC_KEY_MINUS = BIT(11),
    KC_KEY_DLEFT = BIT(12), KC_KEY_DUP = BIT(13), KC_KEY_DRIGHT = BIT(14), KC_KEY_DDOWN = BIT(15),
    KC_KEY_LS_LEFT = BIT(16), KC_KEY_LS_UP = BIT(17), KC_KEY_LS_RIGHT = BIT(18), KC_KEY_LS_DOWN = BIT(19),
    KC_KEY_RS_LEFT = BIT(20), KC_KEY_RS_UP = BIT(21), KC_KEY_RS_RIGHT = BIT(22), KC_KEY_RS_DOWN = BIT(23),
    KC_KEY_LEFT_SL = BIT(24), KC_KEY_LEFT_SR = BIT(25), KC_KEY_RIGHT_SL = BIT(26), KC_KEY_RIGHT_SR = BIT(27),
};

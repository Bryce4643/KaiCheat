// Host stand-in for libounce's <switch.h>: the types the manager's portable
// files (json.c, dbparse.c, cheatfile.c) use, and with KC_PREVIEW what its
// screens use (tests/manager_preview.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int32_t s32;
typedef int64_t s64;
typedef u32 Result;
#define FS_MAX_PATH 0x301
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)

#ifdef KC_PREVIEW
typedef struct {
    u64 down, held;
} PadState;
enum {
    HidNpadButton_A = 1 << 0,
    HidNpadButton_B = 1 << 1,
    HidNpadButton_X = 1 << 2,
    HidNpadButton_Y = 1 << 3,
    HidNpadButton_L = 1 << 6,
    HidNpadButton_R = 1 << 7,
    HidNpadButton_Plus = 1 << 10,
    HidNpadButton_Minus = 1 << 11,
    HidNpadButton_Left = 1 << 12,
    HidNpadButton_Up = 1 << 13,
    HidNpadButton_Right = 1 << 14,
    HidNpadButton_Down = 1 << 15,
    HidNpadButton_StickLLeft = 1 << 16,
    HidNpadButton_StickLUp = 1 << 17,
    HidNpadButton_StickLRight = 1 << 18,
    HidNpadButton_StickLDown = 1 << 19,
};
#define HidNpadStyleSet_NpadStandard 0
bool appletMainLoop(void);
void padUpdate(PadState* pad);
u64 padGetButtonsDown(const PadState* pad);
u64 padGetButtons(const PadState* pad);
void padConfigureInput(u32 max, u32 styles);
void padInitializeDefault(PadState* pad);

typedef struct {
    int unused;
} Framebuffer;
typedef struct NWindow NWindow;
#define PIXEL_FORMAT_RGBA_8888 1
NWindow* nwindowGetDefault(void);
Result framebufferCreate(Framebuffer* fb, NWindow* win, u32 w, u32 h, u32 format, u32 count);
Result framebufferMakeLinear(Framebuffer* fb);
void framebufferClose(Framebuffer* fb);
void* framebufferBegin(Framebuffer* fb, u32* stride);
void framebufferEnd(Framebuffer* fb);

typedef struct {
    int unused;
} ClkrstSession;
#define PcvModuleId_CpuBus 0x40000001
Result clkrstInitialize(void);
void clkrstExit(void);
Result clkrstOpenSession(ClkrstSession* s, u32 module, u32 unk);
void clkrstCloseSession(ClkrstSession* s);
Result clkrstSetClockRate(ClkrstSession* s, u32 hz);
Result clkrstGetClockRate(ClkrstSession* s, u32* hz);
void nsExit(void);
#endif

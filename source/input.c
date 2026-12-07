// SPDX-License-Identifier: GPL-2.0-only
// KaiCheat sees the controllers through the game: it redirects the game's
// imports of nn::hid::GetNpadState and GetNpadStates to wrappers that call
// the SDK, record the buttons, and, while the menu is open, hand the game an
// idle controller so that navigating the menu does not also play the game.
#include "input.h"

// nn::hid::NpadBaseState and the states built on it share this start.
typedef struct {
    s64 sampling_number;
    u64 buttons;
    s32 stick_l[2];
    s32 stick_r[2];
    u32 attributes;
    u32 reserved;
} NpadState;
_Static_assert(sizeof(NpadState) == 0x28, "NpadState layout");

#define SLOT_COUNT 10
static volatile u64 g_slot_buttons[SLOT_COUNT];
static volatile u64 g_slot_tick[SLOT_COUNT];
static volatile bool g_blocked;
static volatile u64 g_last_read_tick;
static u32 g_hooked;

static int slotFor(u32 id) {
    if (id < 8)
        return (int)id;
    if (id == 0x10) // Other
        return 8;
    if (id == 0x20) // Handheld
        return 9;
    return -1;
}

static void record(const NpadState* state, u32 id) {
    const u64 now = kcNowTicks();
    g_last_read_tick = now;
    const int slot = slotFor(id);
    if (slot < 0)
        return;
    g_slot_buttons[slot] = state->buttons;
    g_slot_tick[slot] = now;
}

static void blank(NpadState* state, size_t stride) {
    (void)stride;
    state->buttons = 0;
    state->stick_l[0] = state->stick_l[1] = 0;
    state->stick_r[0] = state->stick_r[1] = 0;
}

// One wrapper pair per state type. The SDK functions are the module's own
// imports, which rtld binds to the SDK: calling them reaches the real ones
// however the game's slots are bound. GetNpadStates returns the number of
// states written in newer SDKs and nothing in older ones; x0 passes through.
#define NPAD_HOOKS(Tag, Mangled, StateSize)                                              \
    extern void real_GetNpadState_##Tag(void* out, const u32* id)                        \
        __asm__("_ZN2nn3hid12GetNpadStateEPNS0_" Mangled "ERKj")                         \
        __attribute__((weak, visibility("default")));                                    \
    extern u64 real_GetNpadStates_##Tag(void* out, int count, const u32* id)             \
        __asm__("_ZN2nn3hid13GetNpadStatesEPNS0_" Mangled "EiRKj")                       \
        __attribute__((weak, visibility("default")));                                    \
    static void hook_GetNpadState_##Tag(void* out, const u32* id) {                      \
        real_GetNpadState_##Tag(out, id);                                                \
        record((NpadState*)out, *id);                                                    \
        if (g_blocked)                                                                   \
            blank((NpadState*)out, StateSize);                                           \
    }                                                                                    \
    static u64 hook_GetNpadStates_##Tag(void* out, int count, const u32* id) {           \
        const u64 result = real_GetNpadStates_##Tag(out, count, id);                     \
        if (count > 0) {                                                                 \
            record((NpadState*)out, *id);                                                \
            if (g_blocked)                                                               \
                for (int i = 0; i < count; i++)                                          \
                    blank((NpadState*)((u8*)out + (size_t)i * (StateSize)), StateSize);  \
        }                                                                                \
        return result;                                                                   \
    }

NPAD_HOOKS(FullKey, "16NpadFullKeyState", 0x28)
NPAD_HOOKS(Handheld, "17NpadHandheldState", 0x28)
NPAD_HOOKS(JoyDual, "16NpadJoyDualState", 0x28)
NPAD_HOOKS(JoyLeft, "16NpadJoyLeftState", 0x28)
NPAD_HOOKS(JoyRight, "17NpadJoyRightState", 0x28)

typedef struct {
    const char* symbol;
    void* real;
    void* hook;
} HidHook;

static const HidHook g_hooks[] = {
    {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadFullKeyStateERKj", (void*)&real_GetNpadState_FullKey, (void*)&hook_GetNpadState_FullKey},
    {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadFullKeyStateEiRKj", (void*)&real_GetNpadStates_FullKey, (void*)&hook_GetNpadStates_FullKey},
    {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadHandheldStateERKj", (void*)&real_GetNpadState_Handheld, (void*)&hook_GetNpadState_Handheld},
    {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadHandheldStateEiRKj", (void*)&real_GetNpadStates_Handheld, (void*)&hook_GetNpadStates_Handheld},
    {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyDualStateERKj", (void*)&real_GetNpadState_JoyDual, (void*)&hook_GetNpadState_JoyDual},
    {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyDualStateEiRKj", (void*)&real_GetNpadStates_JoyDual, (void*)&hook_GetNpadStates_JoyDual},
    {"_ZN2nn3hid12GetNpadStateEPNS0_16NpadJoyLeftStateERKj", (void*)&real_GetNpadState_JoyLeft, (void*)&hook_GetNpadState_JoyLeft},
    {"_ZN2nn3hid13GetNpadStatesEPNS0_16NpadJoyLeftStateEiRKj", (void*)&real_GetNpadStates_JoyLeft, (void*)&hook_GetNpadStates_JoyLeft},
    {"_ZN2nn3hid12GetNpadStateEPNS0_17NpadJoyRightStateERKj", (void*)&real_GetNpadState_JoyRight, (void*)&hook_GetNpadState_JoyRight},
    {"_ZN2nn3hid13GetNpadStatesEPNS0_17NpadJoyRightStateEiRKj", (void*)&real_GetNpadStates_JoyRight, (void*)&hook_GetNpadStates_JoyRight},
};

void kcInputHook(const KcModule* module) {
    KcImportHook hooks[KC_ARRAY_SIZE(g_hooks)];
    u32 n = 0;
    for (u32 i = 0; i < KC_ARRAY_SIZE(g_hooks); i++) {
        // Only a function the SDK has can be wrapped.
        if (!g_hooks[i].real)
            continue;
        hooks[n].symbol = g_hooks[i].symbol;
        hooks[n].replacement = (u64)(uintptr_t)g_hooks[i].hook;
        hooks[n].patched = 0;
        n++;
    }
    kcModulePatchImports(module, hooks, n);
    for (u32 i = 0; i < n; i++)
        g_hooked += hooks[i].patched;
}

u32 kcInputHookedCount(void) {
    return g_hooked;
}

u64 kcInputHeld(void) {
    const u64 now = kcNowTicks();
    const u64 window = kcMsToTicks(200);
    u64 held = 0;
    for (int i = 0; i < SLOT_COUNT; i++) {
        if (g_slot_tick[i] && now - g_slot_tick[i] < window)
            held |= g_slot_buttons[i];
    }
    return held;
}

bool kcInputSeen(void) {
    return g_last_read_tick && kcNowTicks() - g_last_read_tick < kcMsToTicks(1000);
}

void kcInputSetBlocked(bool blocked) {
    g_blocked = blocked;
}

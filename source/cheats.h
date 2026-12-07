// SPDX-License-Identifier: GPL-2.0-only
// Cheat files in Atmosphère's format, and their toggles.txt.
#pragma once
#include "kc.h"

#define KC_MAX_CHEATS 256
#define KC_MAX_NAME 64
#define KC_OPCODE_POOL 0x4000

typedef struct {
    char name[KC_MAX_NAME];
    u32 op_start;
    u32 op_count;
    u64 hotkey;     ///< From a "<ZL+ZR+DUP>" in the name, or 0.
    bool is_master; ///< A {master} code: always on, runs first.
    bool enabled;
    bool invalid;   ///< An opcode does not decode: the cheat never runs.
} KcCheat;

typedef struct {
    KcCheat cheats[KC_MAX_CHEATS];
    u32 count;
    u32 ops[KC_OPCODE_POOL];
    u32 ops_used;
    u32 warnings;
} KcCheatList;

typedef void (*KcWarnFn)(const char* message, u32 line);

/// Parses a cheat file. Malformed lines are skipped and reported through
/// warn, so that one bad line does not lose the whole file.
void kcCheatsParse(KcCheatList* list, const char* text, size_t len, KcWarnFn warn);
/// Applies toggles.txt: "[Cheat Name]" followed by a line "true" or "false".
u32 kcCheatsApplyToggles(KcCheatList* list, const char* text, size_t len);
/// Writes toggles.txt for the current states. Returns its length.
size_t kcCheatsWriteToggles(const KcCheatList* list, char* out, size_t cap);

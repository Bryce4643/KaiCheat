// SPDX-License-Identifier: GPL-2.0-only
// Checked access to the game's memory from inside the game.
#pragma once
#include "kc.h"

/// Forgets the cached memory regions; call once per VM run, as regions change.
void kcMemNewPass(void);
/// Reads memory that is mapped readable. False, and nothing read, otherwise.
bool kcMemRead(u64 address, void* out, size_t size);
/// Writes memory: writable memory directly, static code and read-only data
/// through RO. A write to code that changes it records the original bytes
/// under owner (>= 0) so that kcMemRestore can put them back.
bool kcMemWrite(u64 address, const void* data, size_t size, int owner);
/// Puts back the code bytes that writes by owner changed. Returns how many
/// ranges were restored.
u32 kcMemRestore(int owner);
/// Describes the memory at an address for the log: its region, type,
/// permissions and attributes.
void kcMemDescribe(u64 address, char* out, size_t cap);
/// Counters for the log.
typedef struct {
    u32 read_failures;
    u32 write_failures;
    u32 code_writes;
    u32 journal_full;
    u64 last_bad_address;
} KcMemStats;
extern KcMemStats g_kcMemStats;

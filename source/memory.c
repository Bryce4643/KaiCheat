// SPDX-License-Identifier: GPL-2.0-only
// The cheat VM's memory, from inside the game. Unlike dmnt on Atmosphère,
// which reads and writes through the debugger and fails softly on a bad
// address, KaiCheat touches memory directly: every access is checked with
// svcQueryMemory first, so that a cheat with a stale pointer gets a failed
// access instead of crashing the game.
#include "memory.h"

KcMemStats g_kcMemStats;

// ---------------------------------------------------------- region cache

#define CACHE_SIZE 16
static MemoryInfo g_cache[CACHE_SIZE];
static u32 g_cache_count;
static u32 g_cache_next;

void kcMemNewPass(void) {
    g_cache_count = 0;
    g_cache_next = 0;
}

static bool query(u64 address, MemoryInfo* out) {
    for (u32 i = 0; i < g_cache_count; i++) {
        if (address >= g_cache[i].addr && address - g_cache[i].addr < g_cache[i].size) {
            *out = g_cache[i];
            return true;
        }
    }
    u32 page_info;
    if (R_FAILED(svcQueryMemory(out, &page_info, address)))
        return false;
    g_cache[g_cache_next] = *out;
    g_cache_next = (g_cache_next + 1) % CACHE_SIZE;
    if (g_cache_count < CACHE_SIZE)
        g_cache_count++;
    return true;
}

/// The region holding [address, address + size), if one region holds it.
static bool regionFor(u64 address, size_t size, MemoryInfo* out) {
    if (!size || address + size < address)
        return false;
    if (!query(address, out))
        return false;
    const u32 type = out->type & 0xFF;
    if (type == MemType_Unmapped || type == MemType_Io || type == MemType_Reserved)
        return false;
    return address + size <= out->addr + out->size;
}

static bool isStaticCode(const MemoryInfo* info) {
    const u32 type = info->type & 0xFF;
    return (type == MemType_CodeStatic || type == MemType_ModuleCodeStatic) &&
           !(info->perm & Perm_W) && !info->attr;
}

static void copyIn(void* out, u64 address, size_t size) {
    volatile const u8* src = (volatile const u8*)address;
    switch (size) {
        case 1: *(u8*)out = *src; return;
        case 2: if (!(address & 1)) { u16 v = *(volatile const u16*)src; memcpy(out, &v, 2); return; } break;
        case 4: if (!(address & 3)) { u32 v = *(volatile const u32*)src; memcpy(out, &v, 4); return; } break;
        case 8: if (!(address & 7)) { u64 v = *(volatile const u64*)src; memcpy(out, &v, 8); return; } break;
    }
    for (size_t i = 0; i < size; i++)
        ((u8*)out)[i] = src[i];
}

static void copyOut(u64 address, const void* data, size_t size) {
    volatile u8* dst = (volatile u8*)address;
    switch (size) {
        case 1: *dst = *(const u8*)data; return;
        case 2: if (!(address & 1)) { u16 v; memcpy(&v, data, 2); *(volatile u16*)dst = v; return; } break;
        case 4: if (!(address & 3)) { u32 v; memcpy(&v, data, 4); *(volatile u32*)dst = v; return; } break;
        case 8: if (!(address & 7)) { u64 v; memcpy(&v, data, 8); *(volatile u64*)dst = v; return; } break;
    }
    for (size_t i = 0; i < size; i++)
        dst[i] = ((const u8*)data)[i];
}

bool kcMemRead(u64 address, void* out, size_t size) {
    MemoryInfo info;
    if (!regionFor(address, size, &info) || !(info.perm & Perm_R)) {
        g_kcMemStats.read_failures++;
        g_kcMemStats.last_bad_address = address;
        return false;
    }
    copyIn(out, address, size);
    return true;
}

// ------------------------------------------------------------- journal

#define JOURNAL_SIZE 1024

typedef struct {
    u64 address;
    s16 owner; ///< -1: free.
    u8 size;
    u8 original[8];
} JournalEntry;

static JournalEntry g_journal[JOURNAL_SIZE];
static u32 g_journal_used;

static void journalRecord(int owner, u64 address, const u8* original, size_t size) {
    for (u32 i = 0; i < g_journal_used; i++) {
        const JournalEntry* e = &g_journal[i];
        // The first original of an address is the one to restore.
        if (e->owner == owner && address >= e->address && address + size <= e->address + e->size)
            return;
    }
    u32 slot = g_journal_used;
    for (u32 i = 0; i < g_journal_used; i++) {
        if (g_journal[i].owner < 0) {
            slot = i;
            break;
        }
    }
    if (slot >= JOURNAL_SIZE) {
        g_kcMemStats.journal_full++;
        return;
    }
    if (slot == g_journal_used)
        g_journal_used++;
    JournalEntry* e = &g_journal[slot];
    e->address = address;
    e->owner = (s16)owner;
    e->size = (u8)size;
    memcpy(e->original, original, size);
}

static bool writeCode(u64 address, const void* data, size_t size) {
    const Result rc = kcRoWriteCode(address, data, (u32)size);
    if (R_FAILED(rc)) {
        g_kcMemStats.write_failures++;
        g_kcMemStats.last_bad_address = address;
        return false;
    }
    g_kcMemStats.code_writes++;
    return true;
}

bool kcMemWrite(u64 address, const void* data, size_t size, int owner) {
    MemoryInfo info;
    if (!regionFor(address, size, &info)) {
        g_kcMemStats.write_failures++;
        g_kcMemStats.last_bad_address = address;
        return false;
    }
    if (info.perm & Perm_W) {
        copyOut(address, data, size);
        return true;
    }
    if (!isStaticCode(&info) || size > 8) {
        g_kcMemStats.write_failures++;
        g_kcMemStats.last_bad_address = address;
        return false;
    }
    // Code: RO writes it. Cheats rewrite their patches every period, so
    // only a change is sent.
    u8 current[8];
    copyIn(current, address, size);
    if (!memcmp(current, data, size))
        return true;
    if (owner >= 0 && g_kcConfig.restore_code)
        journalRecord(owner, address, current, size);
    return writeCode(address, data, size);
}

void kcMemDescribe(u64 address, char* out, size_t cap) {
    MemoryInfo info;
    u32 page_info;
    if (R_FAILED(svcQueryMemory(&info, &page_info, address))) {
        kcSnprintf(out, cap, "query failed");
        return;
    }
    kcSnprintf(out, cap, "region %lx+%lx type 0x%x perm %x attr %x", info.addr, info.size,
               info.type, info.perm, info.attr);
}

u32 kcMemRestore(int owner) {
    u32 restored = 0;
    kcMemNewPass();
    for (u32 i = g_journal_used; i-- > 0;) {
        JournalEntry* e = &g_journal[i];
        if (e->owner != owner)
            continue;
        e->owner = -1;
        MemoryInfo info;
        if (!regionFor(e->address, e->size, &info) || !isStaticCode(&info))
            continue;
        u8 current[8];
        copyIn(current, e->address, e->size);
        if (memcmp(current, e->original, e->size) && writeCode(e->address, e->original, e->size))
            restored++;
    }
    while (g_journal_used && g_journal[g_journal_used - 1].owner < 0)
        g_journal_used--;
    return restored;
}

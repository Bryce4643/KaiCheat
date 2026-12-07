// SPDX-License-Identifier: GPL-2.0-only
#include "modules.h"
#include "memory.h"

u32 kcModulesList(KcModule* out, u32 max) {
    u32 count = 0;
    KcModule* current = NULL;
    u64 address = 0;
    for (u32 guard = 0; guard < 0x20000; guard++) {
        MemoryInfo info;
        u32 page_info;
        if (R_FAILED(svcQueryMemory(&info, &page_info, address)))
            break;
        const u32 type = info.type & 0xFF;
        if (type == MemType_CodeStatic && info.perm == Perm_Rx) {
            current = NULL;
            if (count < max) {
                current = &out[count++];
                current->base = info.addr;
                current->text_end = info.addr + info.size;
                current->ro_base = current->ro_end = 0;
                current->end = current->text_end;
            }
        } else if (current && info.addr == current->end &&
                   (type == MemType_CodeStatic || type == MemType_CodeMutable)) {
            if (type == MemType_CodeStatic && info.perm == Perm_R && !current->ro_base) {
                current->ro_base = info.addr;
                current->ro_end = info.addr + info.size;
            }
            current->end = info.addr + info.size;
        } else {
            current = NULL;
        }
        const u64 next = info.addr + info.size;
        if (next <= address)
            break;
        address = next;
    }
    return count;
}

bool kcModuleBuildId(const KcModule* m, u8* out, u32* out_size, u32 max) {
    if (!m->ro_base)
        return false;
    // An ELF note: namesz = 4, descsz, type = NT_GNU_BUILD_ID (3), "GNU\0".
    for (u64 p = m->ro_base; p + 16 + 0x20 <= m->ro_end; p += 4) {
        const volatile u32* w = (const volatile u32*)p;
        if (w[3] != 0x00554E47 || w[0] != 4 || w[2] != 3)
            continue;
        const u32 size = w[1];
        if (size < 8 || size > 0x20)
            continue;
        const u32 n = size < max ? size : max;
        for (u32 i = 0; i < n; i++)
            out[i] = ((const volatile u8*)(p + 16))[i];
        *out_size = n;
        return true;
    }
    return false;
}

// ------------------------------------------------------- import patching

typedef struct {
    s64 tag;
    u64 value;
} ElfDyn;

typedef struct {
    u32 name;
    u8 info;
    u8 other;
    u16 shndx;
    u64 value;
    u64 size;
} ElfSym;

typedef struct {
    u64 offset;
    u64 info;
    s64 addend;
} ElfRela;

enum {
    KC_DT_NULL = 0, KC_DT_PLTRELSZ = 2, KC_DT_STRTAB = 5, KC_DT_SYMTAB = 6, KC_DT_RELA = 7,
    KC_DT_RELASZ = 8, KC_DT_STRSZ = 10, KC_DT_JMPREL = 23,
    KC_R_AARCH64_ABS64 = 257, KC_R_AARCH64_GLOB_DAT = 1025, KC_R_AARCH64_JUMP_SLOT = 1026,
};

/// A dynamic-section pointer: an offset from the module's base, or, if rtld
/// rewrote it in place, an address.
static u64 dynPointer(const KcModule* m, u64 value) {
    if (value >= m->base && value < m->end)
        return value;
    return m->base + value;
}

static bool inModule(const KcModule* m, u64 address, u64 size) {
    return address >= m->base && address + size <= m->end && address + size >= address;
}

static void patchTable(const KcModule* m, u64 table, u64 size, u64 symtab, u64 strtab,
                       u64 strsz, KcImportHook* hooks, u32 count) {
    if (!table || !inModule(m, table, size))
        return;
    for (u64 at = table; at + sizeof(ElfRela) <= table + size; at += sizeof(ElfRela)) {
        const ElfRela* rela = (const ElfRela*)at;
        const u32 type = (u32)rela->info;
        const u32 sym_index = (u32)(rela->info >> 32);
        if ((type != KC_R_AARCH64_GLOB_DAT && type != KC_R_AARCH64_JUMP_SLOT &&
             type != KC_R_AARCH64_ABS64) || !sym_index)
            continue;
        const u64 sym_address = symtab + (u64)sym_index * sizeof(ElfSym);
        if (!inModule(m, sym_address, sizeof(ElfSym)))
            continue;
        const ElfSym* sym = (const ElfSym*)sym_address;
        if (sym->shndx != 0 || sym->name >= strsz) // defined here: not an import
            continue;
        const char* name = (const char*)(strtab + sym->name);
        for (u32 h = 0; h < count; h++) {
            if (kcStrcmp(name, hooks[h].symbol))
                continue;
            const u64 slot = m->base + rela->offset;
            if (!inModule(m, slot, 8))
                break;
            const u64 value = hooks[h].replacement + (type == KC_R_AARCH64_ABS64 ? rela->addend : 0);
            if (kcMemWrite(slot, &value, 8, -1))
                hooks[h].patched++;
            else
                kcLog("cannot redirect %s at %lx", name, slot);
            break;
        }
    }
}

void kcModulePatchImports(const KcModule* m, KcImportHook* hooks, u32 count) {
    const u64 mod0 = m->base + *(const volatile u32*)(m->base + 4);
    if (!inModule(m, mod0, 8) || *(const volatile u32*)mod0 != 0x30444F4D) // "MOD0"
        return;
    const u64 dynamic = mod0 + (s64)*(const volatile s32*)(mod0 + 4);
    u64 strtab = 0, symtab = 0, rela = 0, relasz = 0, jmprel = 0, pltrelsz = 0, strsz = 0;
    for (u64 at = dynamic; inModule(m, at, sizeof(ElfDyn)); at += sizeof(ElfDyn)) {
        const ElfDyn* d = (const ElfDyn*)at;
        if (d->tag == KC_DT_NULL)
            break;
        switch (d->tag) {
            case KC_DT_STRTAB: strtab = dynPointer(m, d->value); break;
            case KC_DT_SYMTAB: symtab = dynPointer(m, d->value); break;
            case KC_DT_RELA: rela = dynPointer(m, d->value); break;
            case KC_DT_RELASZ: relasz = d->value; break;
            case KC_DT_JMPREL: jmprel = dynPointer(m, d->value); break;
            case KC_DT_PLTRELSZ: pltrelsz = d->value; break;
            case KC_DT_STRSZ: strsz = d->value; break;
        }
    }
    if (!strtab || !symtab || !inModule(m, strtab, strsz))
        return;
    kcMemNewPass();
    patchTable(m, rela, relasz, symtab, strtab, strsz, hooks, count);
    patchTable(m, jmprel, pltrelsz, symtab, strtab, strsz, hooks, count);
}

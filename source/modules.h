// SPDX-License-Identifier: GPL-2.0-only
// The game's modules (rtld, main, subsdk*, sdk), found from the memory map.
#pragma once
#include "kc.h"

#define KC_MAX_MODULES 16

typedef struct {
    u64 base;     ///< Start of its text.
    u64 text_end;
    u64 ro_base;  ///< Its read-only data, or 0.
    u64 ro_end;
    u64 end;      ///< End of its data and BSS.
} KcModule;

/// Lists the static modules in address order, which is load order: rtld,
/// main, the subsdks, sdk.
u32 kcModulesList(KcModule* out, u32 max);
/// Finds the GNU build ID note in a module's read-only data.
bool kcModuleBuildId(const KcModule* module, u8* out, u32* out_size, u32 max);

typedef struct {
    const char* symbol; ///< An imported symbol's name.
    u64 replacement;    ///< The address to put in the module's GOT for it.
    u32 patched;        ///< Out: how many slots were redirected.
} KcImportHook;

/// Redirects the imports of a module to the replacements: every GOT slot
/// that a GLOB_DAT, JUMP_SLOT or ABS64 relocation binds to one of the
/// symbols, when the module does not define the symbol itself.
void kcModulePatchImports(const KcModule* module, KcImportHook* hooks, u32 count);

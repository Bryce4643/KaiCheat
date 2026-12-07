// SPDX-License-Identifier: GPL-2.0-only
// KaiCheat's entry: rtld runs kaicheatInit (DT_INIT) after relocating the
// game's modules and before the game's main. It attaches to kaiHEN's RO,
// reaches the SD card through HEN, reads its configuration, redirects the
// game's input and NVN imports, and starts KaiCheat's thread, which loads
// the game's cheats and runs them, the menu and the hotkeys.
#include "cheats.h"
#include "input.h"
#include "memory.h"
#include "modules.h"
#include "ui.h"
#include "vm.h"

#define CONFIG_PATH "/kaihen/config/kaicheat.ini"
#define CHEAT_FILE_MAX 0x20000
#define PROGRAM_MAX 0x4000

/// rtld keeps its record of this module here; MOD0 points at it.
__attribute__((visibility("hidden"), aligned(16))) u8 kaicheatModuleObject[0x400];

extern char __module_start[];

void kcOverlayHook(const KcModule* module);
u32 kcOverlayHookedCount(void);
void kcOverlayLogState(void);

KcCheatList g_kcCheats;

static KcModule g_modules[KC_MAX_MODULES];
static u32 g_module_count;
static KcVmMetadata g_meta;
static u64 g_program_id;
static u8 g_build_id[0x20];
static u32 g_build_id_size;
static char g_cheat_dir[128];
static bool g_have_cheats;

static u32 g_program[PROGRAM_MAX];
static u32 g_program_length;
/// The cheat each program dword came from, for the code journal.
static u16 g_program_owner[PROGRAM_MAX];
static volatile bool g_program_dirty = true;
static KcVm g_vm;

static Handle g_thread;
static u8 g_thread_stack[0x10000] __attribute__((aligned(0x1000)));

// ------------------------------------------------------------- the VM env

/// Logs the first failed accesses at new addresses, with what is there.
static void logFailure(const char* what, u64 address, size_t size) {
    static u64 seen[16];
    static u32 seen_count;
    for (u32 i = 0; i < seen_count; i++)
        if (seen[i] == address)
            return;
    if (seen_count == KC_ARRAY_SIZE(seen))
        return;
    seen[seen_count++] = address;
    const size_t op = g_vm.current_opcode;
    const char* name = op < g_program_length ? g_kcCheats.cheats[g_program_owner[op]].name : "?";
    char where[96];
    kcMemDescribe(address, where, sizeof(where));
    kcLog("%s of %lu byte(s) at %lx failed ('%s', word %lu): %s", what, (u64)size, address, name,
          (u64)op, where);
}

static bool envRead(KcVmEnv* env, u64 address, void* out, size_t size) {
    (void)env;
    if (kcMemRead(address, out, size))
        return true;
    logFailure("read", address, size);
    return false;
}

static bool envWrite(KcVmEnv* env, u64 address, const void* data, size_t size) {
    (void)env;
    const size_t op = g_vm.current_opcode;
    const int owner = op < g_program_length ? g_program_owner[op] : -1;
    if (kcMemWrite(address, data, size, owner))
        return true;
    logFailure("write", address, size);
    return false;
}

static void envDebugLog(KcVmEnv* env, u32 id, u64 value) {
    (void)env;
    static u32 budget = 200;
    if (budget) {
        budget--;
        kcLog("cheat log %x: %016lx", id, value);
    }
}

static KcVmEnv g_env = {envRead, envWrite, envDebugLog, NULL};

// ---------------------------------------------------------------- cheats

void kcCheatSetEnabled(u32 index, bool enabled) {
    if (index >= g_kcCheats.count)
        return;
    KcCheat* c = &g_kcCheats.cheats[index];
    if (c->is_master || c->enabled == enabled)
        return;
    c->enabled = enabled;
    g_program_dirty = true;
    if (!enabled) {
        const u32 restored = kcMemRestore((int)index);
        if (restored)
            kcLog("restored %u code range(s) of '%s'", restored, c->name);
    }
}

void kcCheatsSave(void) {
    if (!g_have_cheats)
        return;
    static char text[0x8000];
    const size_t n = kcCheatsWriteToggles(&g_kcCheats, text, sizeof(text));
    char path[160];
    kcSnprintf(path, sizeof(path), "%s/toggles.txt", g_cheat_dir);
    const Result rc = kcFsWriteFile(path, text, n);
    if (R_FAILED(rc))
        kcLog("cannot save %s: 0x%x", path, rc);
}

static void buildProgram(void) {
    g_program_length = 0;
    for (u32 i = 0; i < g_kcCheats.count; i++) {
        const KcCheat* c = &g_kcCheats.cheats[i];
        if ((!c->is_master && !c->enabled) || c->invalid)
            continue;
        if (g_program_length + c->op_count > PROGRAM_MAX) {
            kcLog("too many opcodes enabled; '%s' does not run", c->name);
            continue;
        }
        for (u32 k = 0; k < c->op_count; k++) {
            g_program[g_program_length] = g_kcCheats.ops[c->op_start + k];
            g_program_owner[g_program_length] = (u16)i;
            g_program_length++;
        }
    }
}

static void parseWarning(const char* message, u32 line) {
    static u32 budget = 40;
    if (budget) {
        budget--;
        kcLog("cheat file line %u: %s", line, message);
    }
}

typedef struct {
    char name[64];
    u32 count;
} FirstText;

static void findText(const char* name, s64 size, void* ctx) {
    (void)size;
    FirstText* f = ctx;
    const size_t n = kcStrlen(name);
    if (n < 5 || !kcStrCaseEqN(name + n - 4, ".txt", 4) || kcStrCaseEqN(name, "toggles.txt", 12))
        return;
    kcLog("  found %s", name);
    if (!f->count++)
        kcStrlcpy(f->name, name, sizeof(f->name));
}

static bool loadCheats(void) {
    static char text[CHEAT_FILE_MAX];
    char bid[17] = "";
    for (u32 i = 0; i < 8 && i < g_build_id_size; i++)
        kcSnprintf(bid + i * 2, 3, "%02X", g_build_id[i]);

    // Switch 2 Editions run with an 04 ID; their Switch 1 cheats use the 01 one.
    const u64 ids[2] = {g_program_id, (g_program_id & 0x00FFFFFFFFFFFFFFull) | 0x0100000000000000ull};
    static const char* const roots[2] = {"/kaihen/contents", "/atmosphere/contents"};
    for (u32 r = 0; r < 2; r++) {
        for (u32 k = 0; k < 2; k++) {
            if (k == 1 && ids[1] == ids[0])
                continue;
            char dir[128], path[160];
            kcSnprintf(dir, sizeof(dir), "%s/%016lX/cheats", roots[r], ids[k]);
            size_t size = 0;
            Result rc = 1;
            if (bid[0]) {
                kcSnprintf(path, sizeof(path), "%s/%s.txt", dir, bid);
                rc = kcFsReadFile(path, text, sizeof(text), &size);
            } else {
                // Without a build ID, take the folder's only cheat file.
                FirstText first = {{0}, 0};
                kcLog("no build ID; listing %s", dir);
                kcFsListFiles(dir, findText, &first);
                if (first.count == 1) {
                    kcSnprintf(path, sizeof(path), "%s/%s", dir, first.name);
                    rc = kcFsReadFile(path, text, sizeof(text), &size);
                } else if (first.count > 1) {
                    kcLog("several cheat files and no build ID to choose; skipping %s", dir);
                }
            }
            if (R_FAILED(rc))
                continue;

            kcLog("reading %s (%lu bytes)", path, (u64)size);
            kcCheatsParse(&g_kcCheats, text, size, parseWarning);
            kcStrlcpy(g_cheat_dir, dir, sizeof(g_cheat_dir));
            for (u32 i = 0; i < g_kcCheats.count; i++) {
                KcCheat* c = &g_kcCheats.cheats[i];
                c->enabled = !c->is_master && c->op_count && g_kcConfig.enabled_by_default;
                const size_t bad = kcVmValidate(&g_kcCheats.ops[c->op_start], c->op_count);
                c->invalid = bad < c->op_count;
                char combo[48] = "";
                if (c->hotkey)
                    kcFormatCombo(c->hotkey, combo, sizeof(combo));
                kcLog("  %s%s: %u words%s%s%s", c->is_master ? "{master} " : "", c->name,
                      c->op_count, combo[0] ? ", hotkey " : "", combo,
                      c->invalid ? ", HAS AN INVALID OPCODE (disabled)" : "");
            }
            kcSnprintf(path, sizeof(path), "%s/toggles.txt", dir);
            if (R_SUCCEEDED(kcFsReadFile(path, text, sizeof(text), &size)))
                kcLog("toggles.txt: %u cheat(s) set", kcCheatsApplyToggles(&g_kcCheats, text, size));
            return true;
        }
    }
    kcLog("no cheat file for %016lX build %s", g_program_id, bid[0] ? bid : "(unknown)");
    kcLog("put it at sdmc:/kaihen/contents/%016lX/cheats/%s.txt", g_program_id,
          bid[0] ? bid : "<build id>");
    return false;
}

// ---------------------------------------------------------------- thread

// Tells KaiCheat Manager which build of the game ran:
// sdmc:/kaihen/kaicheat/games/<program id>.txt.
static void recordGame(void) {
    char text[160], path[64];
    size_t n = kcSnprintf(text, sizeof(text), "program_id=%016lX\nbuild_id=", g_program_id);
    for (u32 i = 0; i < g_build_id_size && n + 3 < sizeof(text); i++)
        n += kcSnprintf(text + n, sizeof(text) - n, "%02X", g_build_id[i]);
    n += kcSnprintf(text + n, n < sizeof(text) ? sizeof(text) - n : 0,
                    "\nkaicheat=" KC_VERSION "\n");
    kcFsCreateDirectory("/kaihen");
    kcFsCreateDirectory("/kaihen/kaicheat");
    kcFsCreateDirectory("/kaihen/kaicheat/games");
    kcSnprintf(path, sizeof(path), "/kaihen/kaicheat/games/%016lX.txt", g_program_id);
    kcFsWriteFile(path, text, n < sizeof(text) ? n : sizeof(text) - 1);
}

// Per game settings: sdmc:/kaihen/kaicheat/games/<program id>.ini.
static void settingsPath(char* path, size_t cap) {
    kcSnprintf(path, cap, "/kaihen/kaicheat/games/%016lX.ini", g_program_id);
}

static bool g_setting_cpu_boost;

static void loadGameSettings(void) {
    char path[64], text[256];
    settingsPath(path, sizeof(path));
    size_t size = 0;
    if (R_FAILED(kcFsReadFile(path, text, sizeof(text) - 1, &size)))
        return;
    text[size] = '\0';
    static const char force_key[] = "force_present_interval=";
    static const char boost_key[] = "cpu_boost=";
    for (size_t i = 0; i < size; i++) {
        if (i && text[i - 1] != '\n')
            continue;
        if (i + sizeof(force_key) - 1 < size && kcStrCaseEqN(text + i, force_key, sizeof(force_key) - 1)) {
            const char v = text[i + sizeof(force_key) - 1];
            if (v >= '1' && v <= '4') {
                kcOverlaySetForcedInterval(v - '0');
                kcLog("Force 60 FPS is on for this game (present interval %c)", v);
            }
        } else if (i + sizeof(boost_key) - 1 < size &&
                   kcStrCaseEqN(text + i, boost_key, sizeof(boost_key) - 1)) {
            g_setting_cpu_boost = text[i + sizeof(boost_key) - 1] == '1';
            if (g_setting_cpu_boost)
                kcLog("CPU boost is on for this game");
        }
    }
}

static void saveGameSettings(void) {
    char path[64], text[96];
    settingsPath(path, sizeof(path));
    const size_t n = kcSnprintf(text, sizeof(text), "force_present_interval=%d\ncpu_boost=%d\n",
                                kcOverlayForcedInterval(), kcCpuBoostOn() ? 1 : 0);
    kcFsCreateDirectory("/kaihen/kaicheat/games");
    kcFsWriteFile(path, text, n);
}

void kcForce60Set(bool on) {
    kcOverlaySetForcedInterval(on ? 1 : 0);
    kcLog("Force 60 FPS %s", on ? "on" : "off");
    saveGameSettings();
}

void kcCpuBoostToggle(void) {
    kcCpuBoostSet(!kcCpuBoostOn());
    saveGameSettings();
}

/// The menu's title: the game's name, which KaiCheat Manager writes to
/// games/<id>.name (it cannot be read from inside the game), or "KaiCheat".
static void loadGameName(void) {
    char path[64];
    kcSnprintf(path, sizeof(path), "/kaihen/kaicheat/games/%016lX.name", g_program_id);
    size_t size = 0;
    if (R_SUCCEEDED(kcFsReadFile(path, g_kcUi.header, sizeof(g_kcUi.header) - 1, &size)) && size) {
        g_kcUi.header[size] = '\0';
        for (size_t i = 0; i < size; i++)
            if (g_kcUi.header[i] == '\r' || g_kcUi.header[i] == '\n')
                g_kcUi.header[i] = '\0';
    }
    if (!g_kcUi.header[0])
        kcSnprintf(g_kcUi.header, sizeof(g_kcUi.header), "KaiCheat");
}

static void threadMain(void* arg) {
    (void)arg;
    if (g_build_id_size)
        recordGame();
    loadGameSettings();
    kcClocksStart(g_setting_cpu_boost);
    g_have_cheats = loadCheats();
    loadGameName();
    if (!g_have_cheats)
        kcSnprintf(g_kcUi.status, sizeof(g_kcUi.status), "No cheat file for this game/version.");
    char combo[48];
    kcFormatCombo(g_kcConfig.menu_combo, combo, sizeof(combo));
    kcLog("ready: %u cheat(s); menu %s (%s), hotkeys %s", g_kcCheats.count,
          g_kcConfig.menu ? "on" : "off", combo, g_kcConfig.hotkeys ? "on" : "off");
    kcLogFlush();

    const u64 interval_ns = (u64)g_kcConfig.interval_ms * 1000000ull;
    u64 last_flush = kcNowTicks();
    u64 last_report = kcNowTicks();
    bool reported_overlay = false;
    for (;;) {
        const u64 held = kcInputHeld();
        const u64 keys = kcUiTick(held);

        if (g_program_dirty) {
            g_program_dirty = false;
            buildProgram();
        }
        if (g_program_length) {
            kcMemNewPass();
            const KcVmResult result = kcVmExecute(&g_vm, g_program, g_program_length, &g_meta,
                                                  &g_env, keys);
            if (result != KcVmResult_Ok) {
                static u32 budget = 10;
                if (budget) {
                    budget--;
                    const size_t at = g_vm.error_ip;
                    kcLog("cheat VM stopped (%d) at word %lu of '%s'", result, (u64)at,
                          at < g_program_length ? g_kcCheats.cheats[g_program_owner[at]].name : "?");
                }
            }
        }

        const u64 now = kcNowTicks();
        if (!reported_overlay && now - last_report > kcMsToTicks(15000)) {
            reported_overlay = true;
            kcOverlayLogState();
            kcLog("input read by game: %s; memory: %u read / %u write failures, %u code writes",
                  kcInputSeen() ? "yes" : "no", g_kcMemStats.read_failures,
                  g_kcMemStats.write_failures, g_kcMemStats.code_writes);
        }
        static u64 last_clock;
        if (now - last_clock > kcMsToTicks(5000)) {
            last_clock = now;
            kcClocksTick();
        }
        if (now - last_flush > kcMsToTicks(1000)) {
            last_flush = now;
            kcLogFlush();
        }
        svcSleepThread(interval_ns);
    }
}

// ------------------------------------------------------------------ init

static void readConfig(void) {
    kcConfigDefaults(&g_kcConfig);
    static char text[0x2000];
    size_t size = 0;
    if (R_SUCCEEDED(kcFsReadFile(CONFIG_PATH, text, sizeof(text) - 1, &size))) {
        kcConfigParse(&g_kcConfig, text, size);
        kcLog("read %s", CONFIG_PATH);
    } else {
        kcLog("no %s; using defaults", CONFIG_PATH);
    }
    kcLogSetEnabled(g_kcConfig.log);
}

static void findMetadata(void) {
    g_module_count = kcModulesList(g_modules, KC_MAX_MODULES);
    const u64 self = (u64)(uintptr_t)__module_start;
    for (u32 i = 0; i < g_module_count; i++)
        kcLog("module %u: %lx-%lx%s", i, g_modules[i].base, g_modules[i].end,
              g_modules[i].base == self ? " (KaiCheat)" : "");

    // Loader maps rtld first and main second, as Atmosphère's dmnt assumes.
    const KcModule* main = g_module_count >= 2 ? &g_modules[1] : &g_modules[0];
    if (g_module_count) {
        g_meta.main_base = main->base;
        g_meta.main_size = main->end - main->base;
        if (kcModuleBuildId(main, g_build_id, &g_build_id_size, sizeof(g_build_id))) {
            char hex[65];
            for (u32 i = 0; i < g_build_id_size; i++)
                kcSnprintf(hex + i * 2, 3, "%02X", g_build_id[i]);
            kcLog("main at %lx, build ID %s", main->base, hex);
        } else {
            kcLog("main at %lx; no build ID found", main->base);
        }
    }
    svcGetInfo(&g_meta.heap_base, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&g_meta.heap_size, InfoType_HeapRegionSize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&g_meta.alias_base, InfoType_AliasRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&g_meta.alias_size, InfoType_AliasRegionSize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&g_meta.aslr_base, InfoType_AslrRegionAddress, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&g_meta.aslr_size, InfoType_AslrRegionSize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&g_program_id, InfoType_ProgramId, CUR_PROCESS_HANDLE, 0);
    kcLog("program %016lX; heap %lx+%lx alias %lx+%lx aslr %lx+%lx", g_program_id,
          g_meta.heap_base, g_meta.heap_size, g_meta.alias_base, g_meta.alias_size,
          g_meta.aslr_base, g_meta.aslr_size);
}

static void installHooks(void) {
    const u64 self = (u64)(uintptr_t)__module_start;
    for (u32 i = 0; i < g_module_count; i++) {
        // Not rtld (0), not KaiCheat. The SDK defines what it exports, so
        // its own slots are left alone by kcModulePatchImports.
        if (i == 0 || g_modules[i].base == self)
            continue;
        if (g_kcConfig.hook_input)
            kcInputHook(&g_modules[i]);
        if (g_kcConfig.menu)
            kcOverlayHook(&g_modules[i]);
    }
    kcLog("hooked %u input import(s), %u NVN import(s)", kcInputHookedCount(),
          kcOverlayHookedCount());
}

static void startThread(void) {
    s32 priority = 44;
    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    Result rc = svcCreateThread(&g_thread, (void*)threadMain, NULL,
                                g_thread_stack + sizeof(g_thread_stack), priority, -2);
    if (R_SUCCEEDED(rc))
        rc = svcStartThread(g_thread);
    if (R_FAILED(rc))
        kcLog("cannot start KaiCheat's thread: 0x%x", rc);
}

__attribute__((visibility("hidden"))) void kaicheatInit(void) {
    kcConfigDefaults(&g_kcConfig);
    kcLog("KaiCheat " KC_VERSION);
    if (R_FAILED(kcRoInit()))
        return; // Without RO there is no SD card and no code writes.
    if (R_SUCCEEDED(kcFsInit()))
        readConfig();
    g_kcUi.fps_shown = g_kcConfig.fps_counter;
    findMetadata();
    installHooks();
    startThread();
}

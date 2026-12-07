// SPDX-License-Identifier: GPL-2.0-only
// Host tests: the cheat file parser, toggles, combos and the cheat VM
// against a fake address space.
#include <stdio.h>
#include <stdlib.h>

#include "cheats.h"
#include "vm.h"


void kcLog(const char* fmt, ...) { (void)fmt; }

static int g_failures;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);               \
            g_failures++;                                                        \
        }                                                                        \
    } while (0)

// ---------------------------------------------------------- fake memory

#define MAIN_BASE 0x8000000ull
#define HEAP_BASE 0x20000000ull
#define REGION 0x10000
static u8 g_main[REGION];
static u8 g_heap[REGION];
static u32 g_writes;

static u8* hostPtr(u64 a, size_t size) {
    if (a >= MAIN_BASE && a + size <= MAIN_BASE + REGION)
        return g_main + (a - MAIN_BASE);
    if (a >= HEAP_BASE && a + size <= HEAP_BASE + REGION)
        return g_heap + (a - HEAP_BASE);
    return NULL;
}

static bool fakeRead(KcVmEnv* env, u64 a, void* out, size_t size) {
    (void)env;
    u8* p = hostPtr(a, size);
    if (!p)
        return false;
    memcpy(out, p, size);
    return true;
}

static bool fakeWrite(KcVmEnv* env, u64 a, const void* data, size_t size) {
    (void)env;
    u8* p = hostPtr(a, size);
    if (!p)
        return false;
    memcpy(p, data, size);
    g_writes++;
    return true;
}

static KcVmEnv g_env = {fakeRead, fakeWrite, NULL, NULL};
static const KcVmMetadata g_meta = {MAIN_BASE, REGION, HEAP_BASE, REGION, 0, 0, 0, 0};
static KcVm g_vm;

static u32 rd32(u8* region, u64 off) {
    u32 v;
    memcpy(&v, region + off, 4);
    return v;
}
static u64 rd64(u8* region, u64 off) {
    u64 v;
    memcpy(&v, region + off, 8);
    return v;
}
static void wr64(u8* region, u64 off, u64 v) {
    memcpy(region + off, &v, 8);
}

static KcVmResult run(const char* text, u64 keys) {
    static KcCheatList list;
    kcCheatsParse(&list, text, strlen(text), NULL);
    static u32 program[KC_OPCODE_POOL];
    size_t n = 0;
    for (u32 i = 0; i < list.count; i++)
        for (u32 k = 0; k < list.cheats[i].op_count; k++)
            program[n++] = list.ops[list.cheats[i].op_start + k];
    return kcVmExecute(&g_vm, program, n, &g_meta, &g_env, keys);
}

static void reset(void) {
    memset(g_main, 0, sizeof(g_main));
    memset(g_heap, 0, sizeof(g_heap));
    g_writes = 0;
}

// ---------------------------------------------------------------- tests

static void testParser(void) {
    const char* file =
        "\xEF\xBB\xBF[Breeze beta98a Sonic Mania 1.04 TID: 01009AA000FAA000 BID: 03FD1524E17A841C]\r\n"
        "\r\n"
        "[Jump in Midair <ZL+ZR+DUP>]\r\n"
        "04000000 0010E994 D503201F \r\n"
        "04000000 0010E998 5280014A \r\n"
        "\r\n"
        "[Unlock All Hidden Options]\r\n"
        "04000000 0006A4B0 B901827F \r\n"
        "Some stray credit line\r\n"
        "[Invincibility <ZL+ZR+DDOWN>]\r\n"
        "04000000 0010583C 52800049 \r\n";
    static KcCheatList list;
    kcCheatsParse(&list, file, strlen(file), NULL);
    CHECK(list.count == 4);
    CHECK(list.cheats[0].op_count == 0);
    CHECK(!strcmp(list.cheats[1].name, "Jump in Midair <ZL+ZR+DUP>"));
    CHECK(list.cheats[1].op_count == 6);
    CHECK(list.cheats[1].hotkey == (KC_KEY_ZL | KC_KEY_ZR | KC_KEY_DUP));
    CHECK(list.cheats[2].hotkey == 0);
    CHECK(list.cheats[2].op_count == 3);
    CHECK(list.cheats[3].hotkey == (KC_KEY_ZL | KC_KEY_ZR | KC_KEY_DDOWN));
    CHECK(list.ops[list.cheats[1].op_start + 2] == 0xD503201F);
    CHECK(list.warnings == 1);

    const char* toggles = "[Jump in Midair <ZL+ZR+DUP>]\ntrue\n\n[Invincibility <ZL+ZR+DDOWN>]\nfalse\n[Nope]\ntrue\n";
    CHECK(kcCheatsApplyToggles(&list, toggles, strlen(toggles)) == 2);
    CHECK(list.cheats[1].enabled && !list.cheats[3].enabled);
    char out[1024];
    size_t n = kcCheatsWriteToggles(&list, out, sizeof(out));
    CHECK(n > 0 && strstr(out, "[Jump in Midair <ZL+ZR+DUP>]\ntrue\n"));
    CHECK(strstr(out, "[Unlock All Hidden Options]\nfalse\n") != NULL);

    // A master code is only a master code first.
    const char* master = "{Master}\n580F0000 00001234\n[A]\n04000000 00000000 00000001\n{Late}\n";
    kcCheatsParse(&list, master, strlen(master), NULL);
    CHECK(list.count == 3 && list.cheats[0].is_master && !list.cheats[2].is_master);
}

static void testCombo(void) {
    u64 m = 0;
    CHECK(kcParseCombo("ZL+ZR+DUP", 9, &m) && m == (KC_KEY_ZL | KC_KEY_ZR | KC_KEY_DUP));
    CHECK(kcParseCombo(" l + ddown + rs ", 16, &m) && m == (KC_KEY_L | KC_KEY_DDOWN | KC_KEY_RS));
    CHECK(kcParseCombo("A++", 3, &m) && m == (KC_KEY_A | KC_KEY_PLUS));
    CHECK(!kcParseCombo("ZL+Q", 4, &m));
    CHECK(!kcParseCombo("", 0, &m));
    char s[64];
    kcFormatCombo(KC_KEY_ZL | KC_KEY_ZR | KC_KEY_DDOWN, s, sizeof(s));
    CHECK(!strcmp(s, "ZL+ZR+DDOWN"));

    KcConfig cfg;
    kcConfigDefaults(&cfg);
    const char* ini = "[cheats]\nenabled_by_default = 1 ; comment\ninterval_ms=50\n[menu]\nopen_combo = ZL+ZR+PLUS\nscale=2\n";
    kcConfigParse(&cfg, ini, strlen(ini));
    CHECK(cfg.enabled_by_default && cfg.interval_ms == 50 && cfg.scale == 2);
    CHECK(cfg.menu_combo == (KC_KEY_ZL | KC_KEY_ZR | KC_KEY_PLUS));
    CHECK(cfg.orientation == KcOrientation_Auto && !cfg.flip_x && !cfg.flip_y);
    // The old "rotate" key is ignored; "orientation" takes names.
    const char* rot = "[menu]\nrotate = 180\norientation = Flip_Y\nflip_x = 1\n";
    kcConfigParse(&cfg, rot, strlen(rot));
    CHECK(cfg.orientation == KcOrientation_FlipY && cfg.flip_x);
    const char* rot2 = "[menu]\norientation = rotate_180\n";
    kcConfigParse(&cfg, rot2, strlen(rot2));
    CHECK(cfg.orientation == KcOrientation_Rotate180);
    const char* rot3 = "[menu]\norientation = sideways\n";
    kcConfigParse(&cfg, rot3, strlen(rot3));
    CHECK(cfg.orientation == KcOrientation_Rotate180);
    CHECK(!cfg.fps_counter);
    const char* fps = "[menu]\nfps_counter = on\n";
    kcConfigParse(&cfg, fps, strlen(fps));
    CHECK(cfg.fps_counter);
}

static void testStoreStatic(void) {
    reset();
    // The Sonic Mania code patches: 4-byte stores into main.
    CHECK(run("[x]\n04000000 0010E994 D503201F\n", 0) == KcVmResult_Ok);
    CHECK(rd32(g_main, 0) == 0); // out of the fake main: dropped, no crash
    CHECK(run("[x]\n04000000 00001000 D503201F\n08100000 00000010 11223344 55667788\n", 0) == KcVmResult_Ok);
    CHECK(rd32(g_main, 0x1000) == 0xD503201F);
    CHECK(rd64(g_heap, 0x10) == 0x1122334455667788ull);
    // 1-byte store writes one byte.
    CHECK(run("[x]\n01000000 00002000 000000AB\n", 0) == KcVmResult_Ok);
    CHECK(g_main[0x2000] == 0xAB && g_main[0x2001] == 0);
}

static void testPointerChain(void) {
    reset();
    // main+0x100 holds a pointer into the heap; [ptr+0x20] = 999.
    wr64(g_main, 0x100, HEAP_BASE + 0x400);
    const char* code =
        "[hp]\n"
        "580F0000 00000100\n"   // R15 = [main+0x100]
        "780F0000 00000020\n"   // R15 += 0x20
        "640F0000 00000000 000003E7\n"; // [R15] = 999 (4 bytes)
    CHECK(run(code, 0) == KcVmResult_Ok);
    CHECK(rd32(g_heap, 0x420) == 999);

    // 5 mode 1: R = [R + rel]
    wr64(g_heap, 0x400, HEAP_BASE + 0x800);
    const char* chain =
        "[chain]\n"
        "58000000 00000100\n"     // R0 = [main+0x100] = heap+0x400
        "58001000 00000000\n"     // R0 = [R0 + 0] = heap+0x800
        "64000000 00000000 00000007\n";
    CHECK(run(chain, 0) == KcVmResult_Ok);
    CHECK(rd32(g_heap, 0x800) == 7);
}

static void testConditionals(void) {
    reset();
    g_main[0x10] = 5;
    const char* code =
        "[c]\n"
        "11050000 00000010 00000005\n" // if [main+0x10] (1 byte) == 5
        "01000000 00000020 00000001\n" //   [main+0x20] = 1
        "21000000\n"                   // else
        "01000000 00000020 00000002\n" //   [main+0x20] = 2
        "20000000\n"
        "11060000 00000010 00000005\n" // if != 5
        "01000000 00000030 00000001\n" //   not run
        "20000000\n"
        "01000000 00000040 00000009\n"; // always
    CHECK(run(code, 0) == KcVmResult_Ok);
    CHECK(g_main[0x20] == 1 && g_main[0x30] == 0 && g_main[0x40] == 9);
    g_main[0x10] = 4;
    CHECK(run(code, 0) == KcVmResult_Ok);
    CHECK(g_main[0x20] == 2);

    // Nested: an inner block inside a skipped block is skipped whole.
    reset();
    const char* nested =
        "[n]\n"
        "11050000 00000010 00000001\n" // if [0x10]==1 (false)
        "11050000 00000011 00000000\n" //   if [0x11]==0
        "01000000 00000050 00000001\n" //     not run
        "20000000\n"
        "01000000 00000051 00000001\n" //   not run
        "20000000\n"
        "01000000 00000052 00000001\n";
    CHECK(run(nested, 0) == KcVmResult_Ok);
    CHECK(g_main[0x50] == 0 && g_main[0x51] == 0 && g_main[0x52] == 1);
}

static void testKeysAndLoops(void) {
    reset();
    const char* keys =
        "[k]\n"
        "80000300\n"                   // if ZL+ZR held
        "01000000 00000060 00000001\n"
        "20000000\n";
    CHECK(run(keys, KC_KEY_ZL) == KcVmResult_Ok && g_main[0x60] == 0);
    CHECK(run(keys, KC_KEY_ZL | KC_KEY_ZR | KC_KEY_A) == KcVmResult_Ok && g_main[0x60] == 1);

    // C4 without auto repeat fires on the press only.
    reset();
    kcVmInit(&g_vm);
    const char* presses =
        "[p]\n"
        "C4000000 00000000 00000001\n" // on A press
        "01000000 00000070 00000001\n" //   [main+0x70] = 1
        "20000000\n";
    g_main[0x70] = 0;
    run(presses, KC_KEY_A);
    CHECK(g_main[0x70] == 1);
    g_main[0x70] = 0;
    run(presses, KC_KEY_A); // still held: no new press
    CHECK(g_main[0x70] == 0);
    run(presses, 0);
    run(presses, KC_KEY_A);
    CHECK(g_main[0x70] == 1);

    // Loop: write 4 consecutive words through R1, incrementing.
    reset();
    const char* loop =
        "[l]\n"
        "40010000 00000000 08000100\n" // R1 = main+0x100
        "30020000 00000004\n"          // loop R2 4 times
        "64011000 00000000 0000ABCD\n" //   [R1] = 0xABCD (4 bytes), R1 += 4
        "31020000\n";
    CHECK(run(loop, 0) == KcVmResult_Ok);
    CHECK(rd32(g_main, 0x100) == 0xABCD && rd32(g_main, 0x10C) == 0xABCD && rd32(g_main, 0x110) == 0);

    // Register arithmetic and register store with memory offset.
    reset();
    const char* math2 =
        "[m]\n"
        "40030000 00000000 00000010\n" // R3 = 0x10
        "94033100 00000005\n"          // R3 = R3 + 5 (T=4, add, dst 3, src 3, immediate)
        "40040000 00000000 00000080\n" // R4 = 0x80
        "A4340300\n"                   // [main + R4] = R3 (T=4, S=3, R=4, O=3, M=0)
        "40050000 00000000 00000004\n" // R5 = 4
        "92253050\n"                   // R5 = R3 * R5 (T=2, mul, dst 5, src1 3, src2 5)
        "A2540400 00000090\n";         // [main + 0x90] = R5 (T=2, S=5, O=4, M=0)
    CHECK(run(math2, 0) == KcVmResult_Ok);
    CHECK(rd32(g_main, 0x80) == 0x15);
    CHECK(g_main[0x90] == 0x54 && g_main[0x91] == 0);

    // Register conditional against a static value.
    reset();
    const char* rc =
        "[r]\n"
        "40060000 00000000 00000007\n"
        "C0456400 00000007\n"          // if (R6 as 4 bytes) == 7
        "01000000 000000A0 00000001\n"
        "20000000\n";
    CHECK(run(rc, 0) == KcVmResult_Ok && g_main[0xA0] == 1);
}

static void testErrors(void) {
    reset();
    // An invalid opcode stops the run but keeps what ran before.
    CHECK(run("[x]\n01000000 00000001 00000001\nB0000000\n01000000 00000002 00000001\n", 0) ==
          KcVmResult_InvalidOpcode);
    CHECK(g_main[1] == 1 && g_main[2] == 0);
    // A loop of 0 iterations wraps and hits the budget instead of hanging.
    CHECK(run("[x]\n30000000 00000000\n31000000\n", 0) == KcVmResult_Budget);
    // Validation finds the bad word.
    const u32 bad[] = {0x04000000, 0x00000010, 0x00000001, 0xB0000000};
    CHECK(kcVmValidate(bad, 4) == 3);
    const u32 truncated[] = {0x08000000, 0x00000010, 0x00000001};
    CHECK(kcVmValidate(truncated, 3) == 0);
}

int main(void) {
    kcConfigDefaults(&g_kcConfig);
    kcVmInit(&g_vm);
    testParser();
    testCombo();
    testStoreStatic();
    testPointerChain();
    testConditionals();
    testKeysAndLoops();
    testErrors();
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("all host tests passed\n");
    return 0;
}

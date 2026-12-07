// SPDX-License-Identifier: GPL-2.0-only
// CPU boost: the CPU at 1702 MHz, the boost rate retail games use while
// loading, through the system's clkrst service (reached through HEN's SM
// proxy, as homebrew reaches it). The firmware snaps the rate to its DVFS
// table and refuses rates outside it.
//
// Only the CPU: on Switch 2, raising the GPU or memory clock makes the
// firmware halve the CPU (seen by fastcars-recomp-nx2, whose findings this
// follows). A rate set through clkrst stays set after the game exits, so
// while the boost is on a marker file says so, and the next game that starts
// with the boost off (or KaiCheat Manager) puts the CPU back to stock. Without
// the marker a raised clock is the system's own (loading boost): left alone.
#include "kc.h"
#include <kaihen.h>

#define MHZ 1000000u
#define BOOST_HZ (1702 * MHZ)
#define STOCK_HZ (1100 * MHZ)
/// Below this the system has lowered the CPU (heat, power): leave it.
#define THROTTLED_HZ (1000 * MHZ)
#define MARKER "/kaihen/kaicheat/cpu_boosted"

enum {
    Clkrst_OpenSession = 0,
    ClkrstSession_SetClockRate = 7,
    ClkrstSession_GetClockRate = 8,
    ClkrstSession_GetPossibleClockRates = 10,
};
#define PCV_MODULE_CPU_BUS 0x40000001u

static Service g_cpu;
static bool g_open;
static bool g_tried;
static volatile bool g_boost;
static u32 g_achieved;     ///< What the firmware snapped the boost to.
static u32 g_start_hz;     ///< The rate when the game started.
static volatile u32 g_now_hz;
static bool g_backed_off;

static Result getRate(u32* out) {
    return serviceDispatchOut(&g_cpu, ClkrstSession_GetClockRate, *out);
}

static Result setRate(u32 hz) {
    return serviceDispatchIn(&g_cpu, ClkrstSession_SetClockRate, hz);
}

static Result openClkrst(Service* out) {
    Service hen;
    Result rc = kcRoOpenHen(&hen);
    if (R_FAILED(rc))
        return rc;
    Handle sm_handle = INVALID_HANDLE;
    rc = henGetServiceManager(&hen, &sm_handle);
    serviceClose(&hen);
    if (R_FAILED(rc))
        return rc;
    // HEN's SM proxy takes TIPC as SM does.
    TipcService sm;
    tipcCreate(&sm, sm_handle);
    const SmServiceName name = smEncodeName("clkrst");
    Handle clkrst = INVALID_HANDLE;
    rc = tipcDispatchIn(&sm, 1, name, .out_handle_attrs = {SfOutHandleAttr_HipcMove},
                        .out_handles = &clkrst);
    tipcClose(&sm);
    if (R_FAILED(rc))
        return rc;
    serviceCreate(out, clkrst);
    return 0;
}

static bool ensureOpen(void) {
    if (g_tried)
        return g_open;
    g_tried = true;
    Service clkrst;
    Result rc = openClkrst(&clkrst);
    if (R_FAILED(rc)) {
        kcLog("clocks: cannot open clkrst: 0x%x", rc);
        return false;
    }
    const struct {
        u32 module;
        u32 unk;
    } in = {PCV_MODULE_CPU_BUS, 3};
    rc = serviceDispatchIn(&clkrst, Clkrst_OpenSession, in, .out_num_objects = 1,
                           .out_objects = &g_cpu);
    serviceClose(&clkrst);
    if (R_FAILED(rc)) {
        kcLog("clocks: cannot open the CPU clock: 0x%x", rc);
        return false;
    }
    g_open = true;
    u32 hz = 0;
    getRate(&hz);
    g_start_hz = hz;
    g_now_hz = hz;
    u32 rates[32] = {0};
    struct {
        s32 type;
        s32 count;
    } out = {0, 0};
    const s32 max = KC_ARRAY_SIZE(rates);
    char list[160] = "";
    if (R_SUCCEEDED(serviceDispatchInOut(&g_cpu, ClkrstSession_GetPossibleClockRates, max, out,
                                         .buffer_attrs = {SfBufferAttr_HipcAutoSelect | SfBufferAttr_Out},
                                         .buffers = {{rates, sizeof(rates)}}))) {
        size_t n = 0;
        for (s32 i = 0; i < out.count && i < max && n + 6 < sizeof(list); i++)
            n += kcSnprintf(list + n, sizeof(list) - n, " %u", rates[i] / MHZ);
    }
    kcLog("clocks: CPU at %u MHz; possible (%s):%s", hz / MHZ, out.type == 2 ? "range" : "list",
          list[0] ? list : " ?");
    return true;
}

void kcClocksStart(bool boost) {
    if (!ensureOpen())
        return;
    if (boost) {
        kcCpuBoostSet(true);
        return;
    }
    char c;
    size_t size = 0;
    if (R_FAILED(kcFsReadFile(MARKER, &c, 1, &size)))
        return;
    kcFsDeleteFile(MARKER);
    if (g_start_hz > STOCK_HZ + 2 * MHZ) {
        // Left raised by a game that had the boost on.
        const Result rc = setRate(STOCK_HZ);
        getRate((u32*)&g_now_hz);
        kcLog("clocks: CPU was left boosted at %u MHz; back to stock: rc 0x%x, now %u MHz",
              g_start_hz / MHZ, rc, g_now_hz / MHZ);
        g_start_hz = STOCK_HZ;
    }
}

void kcCpuBoostSet(bool on) {
    if (!ensureOpen())
        return;
    g_boost = on;
    g_backed_off = false;
    const u32 want = on ? BOOST_HZ : (g_start_hz > STOCK_HZ + 2 * MHZ || !g_start_hz ? STOCK_HZ : g_start_hz);
    if (on)
        kcFsWriteFile(MARKER, "1", 1);
    const Result rc = setRate(want);
    if (!on)
        kcFsDeleteFile(MARKER);
    u32 now = 0;
    getRate(&now);
    g_now_hz = now;
    if (on)
        g_achieved = now;
    kcLog("clocks: CPU boost %s: set %u MHz, rc 0x%x, now %u MHz", on ? "on" : "off", want / MHZ,
          rc, now / MHZ);
}

bool kcCpuBoostOn(void) {
    return g_boost;
}

u32 kcCpuMhz(void) {
    return g_now_hz / MHZ;
}

void kcClocksTick(void) {
    if (!g_open)
        return;
    u32 hz = 0;
    if (R_FAILED(getRate(&hz)))
        return;
    g_now_hz = hz;
    if (!g_boost || g_backed_off)
        return;
    const u32 want = g_achieved ? g_achieved : BOOST_HZ;
    if (hz + 2 * MHZ >= want)
        return;
    if (hz < THROTTLED_HZ) {
        // The system lowered the CPU below stock: do not fight it.
        g_backed_off = true;
        kcLog("clocks: the system lowered the CPU to %u MHz; CPU boost backs off", hz / MHZ);
        return;
    }
    // Reset to a normal rate (a performance mode change): set it again.
    setRate(BOOST_HZ);
    getRate((u32*)&g_now_hz);
    kcLog("clocks: CPU was %u MHz; boost set again, now %u MHz", hz / MHZ, g_now_hz / MHZ);
}

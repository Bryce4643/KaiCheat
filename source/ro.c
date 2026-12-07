// SPDX-License-Identifier: GPL-2.0-only
// KaiCheat's session with kaiHEN's RO, as kaiHEN's attach module opens it:
// ldr:ro through the game SDK's own SM client, then AttachProcess, which
// binds the session to the game without making it the game's NRO context.
// On that session KaiCheat writes the game's code (WriteCode) and opens a
// HEN homebrew session, through which it reaches the SD card.
#include "kc.h"
#include <kaihen.h>

// The game SDK's SM client. Weak: a game whose SDK lacks them gets the
// fallback below.
extern Result nnSmInitialize(void) __asm__("_ZN2nn2sm10InitializeEv")
    __attribute__((weak, visibility("default")));
extern void nnSmFinalize(void) __asm__("_ZN2nn2sm8FinalizeEv")
    __attribute__((weak, visibility("default")));
extern Result nnSmGetServiceHandle(Handle* out, const char* name, size_t length)
    __asm__("_ZN2nn2sm16GetServiceHandleEPNS_3svc6HandleEPKcm")
    __attribute__((weak, visibility("default")));

static Service g_ro;
static bool g_ready;

static Result openThroughSdk(Handle* out) {
    if (!nnSmInitialize || !nnSmFinalize || !nnSmGetServiceHandle)
        return MAKERESULT(Module_Libnx, LibnxError_NotFound);
    Result rc = nnSmInitialize();
    if (R_FAILED(rc))
        return rc;
    static const char Name[] = "ldr:ro";
    rc = nnSmGetServiceHandle(out, Name, sizeof(Name) - 1);
    nnSmFinalize();
    return rc;
}

/// A connection of our own to sm: (TIPC, as SM speaks since 12.0.0), for an
/// SDK without the functions above. It is closed again right away.
static Result openThroughPort(Handle* out) {
    Handle sm = INVALID_HANDLE;
    Result rc = svcConnectToNamedPort(&sm, "sm:");
    if (R_FAILED(rc))
        return rc;
    TipcService s;
    tipcCreate(&s, sm);
    const u64 pid_placeholder = 0;
    rc = tipcDispatchIn(&s, 0, pid_placeholder, .in_send_pid = true);
    if (R_SUCCEEDED(rc)) {
        const SmServiceName name = smEncodeName("ldr:ro");
        rc = tipcDispatchIn(&s, 1, name,
                            .out_handle_attrs = {SfOutHandleAttr_HipcMove},
                            .out_handles = out);
    }
    tipcClose(&s);
    return rc;
}

Result kcRoInit(void) {
    if (g_ready)
        return 0;
    Handle session = INVALID_HANDLE;
    Result rc = openThroughSdk(&session);
    if (R_FAILED(rc)) {
        kcLog("ldr:ro through the SDK failed (0x%x), trying sm: directly", rc);
        rc = openThroughPort(&session);
    }
    if (R_FAILED(rc)) {
        kcLog("cannot open ldr:ro: 0x%x", rc);
        return rc;
    }
    serviceCreate(&g_ro, session);
    rc = kaihenAttachProcess(&g_ro);
    if (R_FAILED(rc)) {
        kcLog("AttachProcess failed: 0x%x", rc);
        serviceClose(&g_ro);
        return rc;
    }
    g_ready = true;
    return 0;
}

bool kcRoReady(void) {
    return g_ready;
}

Result kcRoWriteCode(u64 address, const void* data, u32 size) {
    if (!g_ready)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    const KaihenCodeWrite write = {address, size, 0};
    return kaihenWriteCode(&g_ro, &write, 1, data, size, NULL);
}

Result kcRoOpenHen(Service* out) {
    if (!g_ready)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    return kaihenOpenHomebrewSession(&g_ro, out);
}

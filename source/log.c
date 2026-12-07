// SPDX-License-Identifier: GPL-2.0-only
// A log in memory that KaiCheat's thread writes to sdmc:/kaihen/kaicheat/log.txt.
// Any thread may log; only KaiCheat's thread touches the SD card.
#include "kc.h"

#define LOG_PATH "/kaihen/kaicheat/log.txt"

static char g_buffer[0x4000];
static size_t g_length;
static u32 g_lock;
static bool g_enabled = true;
static bool g_file_ready;
static s64 g_file_offset;
static u64 g_start_tick;

static void lock(void) {
    kcLock(&g_lock);
}

static void unlock(void) {
    kcUnlock(&g_lock);
}

void kcLogSetEnabled(bool enabled) {
    g_enabled = enabled;
}

void kcLog(const char* fmt, ...) {
    if (!g_enabled)
        return;
    if (!g_start_tick)
        g_start_tick = kcNowTicks();
    char line[320];
    const u64 ms = kcTicksToMs(kcNowTicks() - g_start_tick);
    int n = kcSnprintf(line, sizeof(line), "[%5lu.%03lu] ", ms / 1000, ms % 1000);
    va_list ap;
    va_start(ap, fmt);
    n += kcVsnprintf(line + n, sizeof(line) - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(line) - 2)
        n = sizeof(line) - 2;
    line[n++] = '\n';

    lock();
    if (g_length + n <= sizeof(g_buffer)) {
        memcpy(g_buffer + g_length, line, n);
        g_length += n;
    }
    unlock();
}

void kcLogFlush(void) {
    if (!g_enabled || !kcFsReady())
        return;
    if (!g_file_ready) {
        kcFsCreateDirectory("/kaihen");
        kcFsCreateDirectory("/kaihen/kaicheat");
        kcFsDeleteFile(LOG_PATH);
        if (R_FAILED(kcFsCreateFile(LOG_PATH)))
            return;
        g_file_ready = true;
        g_file_offset = 0;
    }

    static char chunk[sizeof(g_buffer)];
    lock();
    const size_t n = g_length;
    memcpy(chunk, g_buffer, n);
    g_length = 0;
    unlock();
    if (!n)
        return;
    if (R_SUCCEEDED(kcFsWriteAt(LOG_PATH, g_file_offset, chunk, n)))
        g_file_offset += n;
}

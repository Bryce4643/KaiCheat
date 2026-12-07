// SPDX-License-Identifier: GPL-2.0-only
// sdmc:/switch/kaicheat-manager/log.txt, rewritten at each start.
#include "app.h"
#include <stdarg.h>
#include <stdio.h>

static FILE* g_log;

void logOpen(void) {
    makeDirs(APP_DIR);
    g_log = fopen(APP_DIR "/log.txt", "w");
    appLog(APP_NAME " " KC_VERSION);
}

void logClose(void) {
    if (g_log)
        fclose(g_log);
    g_log = NULL;
}

void appLog(const char* fmt, ...) {
    if (!g_log)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
}

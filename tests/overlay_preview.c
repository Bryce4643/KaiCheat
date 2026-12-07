// SPDX-License-Identifier: GPL-2.0-only
// Renders the in-game menu, a notice and the frame rate counter on the PC,
// as raw RGBA files, to check the layout without a console:
//     make preview HOSTCC=clang EXE=.exe
// tools/preview.py puts them over a screenshot.
#include <stdio.h>
#include <stdlib.h>

#include "ui.h"

KcCheatList g_kcCheats;
static bool g_force60 = true, g_boost = true;

void kcLog(const char* fmt, ...) {
    (void)fmt;
}
void kcCheatSetEnabled(u32 index, bool enabled) {
    g_kcCheats.cheats[index].enabled = enabled;
}
void kcCheatsSave(void) {}
void kcForce60Set(bool on) {
    g_force60 = on;
}
void kcCpuBoostToggle(void) {
    g_boost = !g_boost;
}
void kcOverlaySetForcedInterval(int interval) {
    g_force60 = interval != 0;
}
int kcOverlayForcedInterval(void) {
    return g_force60 ? 1 : 0;
}
bool kcCpuBoostOn(void) {
    return g_boost;
}
void kcInputSetBlocked(bool blocked) {
    (void)blocked;
}
bool kcOverlayAvailable(void) {
    return true;
}

static void add(const char* name, bool on, u32 ops, bool master) {
    KcCheat* c = &g_kcCheats.cheats[g_kcCheats.count++];
    kcStrlcpy(c->name, name, sizeof(c->name));
    c->enabled = on;
    c->op_count = ops;
    c->is_master = master;
}

static void save(const char* dir, const char* name, const u32* px, u32 w, u32 h, u32 radius) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s_%ux%u_r%u.rgba", dir, name, w, h, radius);
    FILE* f = fopen(path, "wb");
    if (!f) {
        perror(path);
        exit(1);
    }
    fwrite(px, 4, (size_t)w * h, f);
    fclose(f);
    printf("%s\n", path);
}

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : ".";
    add("{Master Code}", true, 2, true);
    add("Infinite Health", true, 1, false);
    add("Max Money", true, 1, false);
    add("Moon Jump <ZL+ZR+DUP>", false, 1, false);
    add("No Reload", true, 1, false);
    add("--- Weapons ---", false, 0, false);
    add("Infinite Stamina", true, 1, false);
    add("One Hit Kill", false, 1, false);
    add("Infinite Ammo", false, 1, false);
    add("Invisibility", false, 1, false);
    add("Super Speed x2 (very long name that does not fit the menu)", false, 1, false);
    add("Pok\xC3\xA9mon-style caf\xC3\xA9 \xE2\x80\x94 test", false, 1, false);
    kcSnprintf(g_kcUi.header, sizeof(g_kcUi.header), "Dying Light");
    g_kcUi.cursor = 2;
    g_kcUi.scroll = 1;
    kcSnprintf(g_kcUi.toast, sizeof(g_kcUi.toast), "Moon Jump: ON");

    static u32 px[704 * 600];
    for (u32 size = 0; size < 2; size++) {
        u32 w, h;
        const char* sz = size ? "large" : "small";
        char name[32];
        kcUiPanelSize(KcUiMode_Menu, size, &w, &h);
        KcCanvas c = {px, w, h, size};
        kcUiDraw(&c, KcUiMode_Menu);
        snprintf(name, sizeof(name), "menu_%s", sz);
        save(dir, name, px, w, h, kcUiPanelRadius(KcUiMode_Menu, size));

        kcUiPanelSize(KcUiMode_Toast, size, &w, &h);
        c = (KcCanvas){px, w, h, size};
        kcUiDraw(&c, KcUiMode_Toast);
        snprintf(name, sizeof(name), "toast_%s", sz);
        save(dir, name, px, w, h, kcUiPanelRadius(KcUiMode_Toast, size));

        const KcFpsInfo info = {598, 1, 1689};
        kcUiFpsSize(&info, size, &w, &h);
        c = (KcCanvas){px, w, h, size};
        kcUiDrawFps(&c, &info);
        snprintf(name, sizeof(name), "fps_%s", sz);
        save(dir, name, px, w, h, kcUiFpsRadius(size));
    }
    return 0;
}

// SPDX-License-Identifier: GPL-2.0-only
// Renders KaiCheat Manager's screens on the PC (raw RGBA, 1280x720), to
// check the layout without a console. Builds main.c with the system calls
// stubbed (tests/manager_shim/switch.h with KC_PREVIEW):
//     manager_preview <out dir> [icon.jpg ...]
#define main managerMain
#include "../manager/source/main.c"
#undef main

#include <stdio.h>

#include "stb_image.h"

// ------------------------------------------------------------ the stubs

/// The logo from manager/data (run from the project's folder).
const u32* logoImage(bool big, int* size) {
    static u32* images[2];
    static int sizes[2];
    const int i = big ? 1 : 0;
    if (!images[i]) {
        FILE* f = fopen(big ? "manager/data/logo_big.png" : "manager/data/logo_small.png", "rb");
        if (f) {
            static u8 data[1 << 20];
            const size_t n = fread(data, 1, sizeof(data), f);
            fclose(f);
            int w = 0, h = 0, c = 0;
            images[i] = (u32*)stbi_load_from_memory(data, (int)n, &w, &h, &c, 4);
            sizes[i] = w;
        }
    }
    *size = sizes[i];
    return images[i];
}

static u32 g_frame[SCREEN_W * SCREEN_H];
bool appletMainLoop(void) { return true; }
void padUpdate(PadState* pad) { (void)pad; }
u64 padGetButtonsDown(const PadState* pad) { (void)pad; return 0; }
u64 padGetButtons(const PadState* pad) { (void)pad; return 0; }
void padConfigureInput(u32 max, u32 styles) { (void)max; (void)styles; }
void padInitializeDefault(PadState* pad) { (void)pad; }
NWindow* nwindowGetDefault(void) { return NULL; }
Result framebufferCreate(Framebuffer* fb, NWindow* win, u32 w, u32 h, u32 format, u32 count) {
    (void)fb; (void)win; (void)w; (void)h; (void)format; (void)count;
    return 0;
}
Result framebufferMakeLinear(Framebuffer* fb) { (void)fb; return 0; }
void framebufferClose(Framebuffer* fb) { (void)fb; }
void* framebufferBegin(Framebuffer* fb, u32* stride) {
    (void)fb;
    *stride = SCREEN_W * 4;
    return g_frame;
}
void framebufferEnd(Framebuffer* fb) { (void)fb; }
Result clkrstInitialize(void) { return 0; }
void clkrstExit(void) {}
Result clkrstOpenSession(ClkrstSession* s, u32 module, u32 unk) { (void)s; (void)module; (void)unk; return 0; }
void clkrstCloseSession(ClkrstSession* s) { (void)s; }
Result clkrstSetClockRate(ClkrstSession* s, u32 hz) { (void)s; (void)hz; return 0; }
Result clkrstGetClockRate(ClkrstSession* s, u32* hz) { (void)s; *hz = 1689000000; return 0; }
void nsExit(void) {}

void logOpen(void) {}
void logClose(void) {}
void appLog(const char* fmt, ...) { (void)fmt; }
bool g_netInsecure, g_netHandshakeFailed;
void gamesLoad(GameList* list) { (void)list; }
void gamesFree(GameList* list) { (void)list; }
Game* gamesFind(GameList* list, u64 id) { (void)list; (void)id; return NULL; }
Game* gamesAdd(GameList* list, u64 id) { (void)list; (void)id; return NULL; }
void gameRefresh(Game* game) { (void)game; }
void gameDetectBuildId(Game* game) { (void)game; }
bool cheatFileIdentify(const char* path, CheatFileInfo* info, char* error, size_t error_size) {
    (void)path; (void)info; (void)error; (void)error_size;
    return false;
}
u32 cheatFileNames(const char* path, char (*names)[64], u32 max) { (void)path; (void)names; (void)max; return 0; }
bool installModule(u64 id, char* error, size_t error_size) { (void)id; (void)error; (void)error_size; return true; }
bool removeModule(u64 id, char* error, size_t error_size) { (void)id; (void)error; (void)error_size; return true; }
bool installCheatFile(const char* source, u64 id, const char* bid, char* error, size_t error_size) {
    (void)source; (void)id; (void)bid; (void)error; (void)error_size;
    return true;
}
bool moduleOutdated(u64 id) { (void)id; return false; }
u32 listCheatFiles(u64 id, CheatFileEntry* out, u32 max) {
    (void)id;
    if (max < 2)
        return 0;
    snprintf(out[0].path, sizeof(out[0].path), "sdmc:/kaihen/contents/01008C8012920000/cheats/8E9978D50BDD20B4.txt");
    snprintf(out[0].bid, sizeof(out[0].bid), "8E9978D50BDD20B4");
    out[0].atmosphere = false;
    snprintf(out[1].path, sizeof(out[1].path), "sdmc:/atmosphere/contents/01008C8012920000/cheats/1234567890ABCDEF.txt");
    snprintf(out[1].bid, sizeof(out[1].bid), "1234567890ABCDEF");
    out[1].atmosphere = true;
    return 2;
}
bool dirExists(const char* path) { (void)path; return true; }
bool fileExists(const char* path) { (void)path; return false; }
void netExit(void) {}
DownloadResult downloadCheats(Game* game, bool overwrite, u32* count, char* message, size_t message_size) {
    (void)game; (void)overwrite; (void)count; (void)message; (void)message_size;
    return Download_Error;
}

// ------------------------------------------------------------- previews

static const char* g_dir;

static void save(const char* name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.rgba", g_dir, name);
    FILE* f = fopen(path, "wb");
    if (!f) {
        perror(path);
        exit(1);
    }
    fwrite(g_frame, 4, SCREEN_W * SCREEN_H, f);
    fclose(f);
    printf("%s\n", path);
}

static void addGame(u64 id, const char* name, const char* version, bool module, u32 files, bool installed,
                    const char* jpeg) {
    if (g_games.count == g_games.capacity) {
        g_games.capacity = g_games.capacity ? g_games.capacity * 2 : 16;
        g_games.items = realloc(g_games.items, g_games.capacity * sizeof(Game));
    }
    Game* g = &g_games.items[g_games.count++];
    memset(g, 0, sizeof(*g));
    g->id = id;
    snprintf(g->name, sizeof(g->name), "%s", name);
    snprintf(g->version, sizeof(g->version), "%s", version);
    g->version_number = 393216;
    g->module = module;
    g->cheat_files = files;
    g->installed = installed;
    snprintf(g->bid, sizeof(g->bid), "8E9978D50BDD20B4");
    g->bid_source = BidSource_Database;
    g->bid_tried = true;
    if (jpeg) {
        FILE* f = fopen(jpeg, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            const long n = ftell(f);
            fseek(f, 0, SEEK_SET);
            g->icon_jpeg = malloc((size_t)n);
            g->icon_jpeg_size = (u32)fread(g->icon_jpeg, 1, (size_t)n, f);
            fclose(f);
        }
    }
}

int main(int argc, char** argv) {
    g_dir = argc > 1 ? argv[1] : ".";
    const char* icons[6] = {0};
    for (int i = 2; i < argc && i < 8; i++)
        icons[i - 2] = argv[i];
    addGame(0x0100000000010000, "Astral Racer Deluxe", "1.2.0", false, 0, true, icons[0]);
    addGame(0x0100670014482000, "Assassin's Creed: The Ezio Collection", "1.0.2", true, 1, true, icons[1]);
    addGame(0x01008C8012920000, "Dying Light: Platinum Edition", "1.4.0", true, 2, true, icons[2]);
    addGame(0x01009AA000FAA000, "Sonic Mania", "1.06.0503", true, 1, true, icons[3]);
    addGame(0x0100F2C0115B6000, "Pok\xC3\xA9mon-style Caf\xC3\xA9 Mix", "2.0.1", false, 1, true, icons[4]);
    addGame(0x0100AAAA00000000, "Title 0100AAAA00000000", "", false, 1, false, NULL);
    gfxInit();
    splash("Loading your games\xE2\x80\xA6");
    save("splash");

    Home h = {2, 2.f, false, 0};
    for (int i = 0; i < 8; i++) {
        iconsFrame();
        if (gfxBegin()) {
            homeDraw(&h);
            gfxEnd();
        }
    }
    save("home");
    h.top = true;
    h.action = 3;
    h.cursor = 0;
    h.pos = 0;
    if (gfxBegin()) {
        homeDraw(&h);
        gfxEnd();
    }
    save("home_top");

    h = (Home){2, 2.f, false, 0};
    g_redraw = homeDraw;
    g_redraw_ctx = &h;
    frameWithPanel("Cheats downloaded",
                   "197 cheat(s) saved for build 8E9978D50BDD20B4.\n\nStart Dying Light, then press "
                   "L + D-Pad Down + R-Stick (click) to open the cheat menu.\n\nCheats from "
                   "switch-cheats-db; all credit to their authors.",
                   "(A) OK     (B) Cancel");
    save("dialog");

    GameScreen* s = calloc(1, sizeof(GameScreen));
    s->game = &g_games.items[2];
    s->file_count = listCheatFiles(0, s->files, 32);
    s->view.cursor = 3;
    for (int i = 0; i < 3; i++) {
        iconsFrame();
        if (gfxBegin()) {
            gameDraw(s);
            gfxEnd();
        }
    }
    save("game");

    Picker p = {{1, 0}, "Which game is this cheat file for?"};
    for (int i = 0; i < 3; i++) {
        iconsFrame();
        if (gfxBegin()) {
            pickerDraw(&p);
            gfxEnd();
        }
    }
    save("picker");
    return 0;
}

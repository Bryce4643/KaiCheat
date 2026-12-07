// SPDX-License-Identifier: GPL-2.0-only
// KaiCheat Manager's screens: the games, one game, the SD card browser and a
// cheat file's entries.
#include "app.h"
#include "gfx.h"
#include <dirent.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define KEY_UP (HidNpadButton_Up | HidNpadButton_StickLUp)
#define KEY_DOWN (HidNpadButton_Down | HidNpadButton_StickLDown)
#define KEY_LEFT (HidNpadButton_Left | HidNpadButton_StickLLeft)
#define KEY_RIGHT (HidNpadButton_Right | HidNpadButton_StickLRight)
#define KEY_PAGE_UP (KEY_LEFT | HidNpadButton_L)
#define KEY_PAGE_DOWN (KEY_RIGHT | HidNpadButton_R)
#define REPEATING (KEY_UP | KEY_DOWN | KEY_PAGE_UP | KEY_PAGE_DOWN)

#define HEADER_H 92
#define FOOTER_Y 640
#define ROW_H 56
#define MARGIN 48
#define LIST_TOP (HEADER_H + 20)
#define C_BODY PAINT_HEX(0xCFD2D7)

static PadState g_pad;
static u64 g_down;
static bool g_quit;
static GameList g_games;

// What is behind a dialog: the current screen's drawing.
static void (*g_redraw)(void*);
static void* g_redraw_ctx;

// ------------------------------------------------------------------ input

static void readInput(void) {
    static u64 repeat_key;
    static int repeat_frames;
    if (!appletMainLoop()) {
        g_quit = true;
        g_down = 0;
        return;
    }
    padUpdate(&g_pad);
    const u64 down = padGetButtonsDown(&g_pad);
    const u64 held = padGetButtons(&g_pad);
    g_down = down;
    if (down & REPEATING) {
        repeat_key = down & REPEATING;
        repeat_frames = 0;
    } else if (repeat_key && (held & repeat_key)) {
        repeat_frames++;
        if (repeat_frames > 18 && (repeat_frames - 18) % 4 == 0)
            g_down |= repeat_key;
    } else {
        repeat_key = 0;
    }
}

// ----------------------------------------------------------------- chrome

static void drawHeader(const char* title, const char* right) {
    int rw = right ? gfxTextWidth(&g_font_small, right) : 0;
    if (rw > 380)
        rw = 380;
    gfxText(&g_font_heading, MARGIN, HEADER_H / 2, title, C_TEXT,
            SCREEN_W - 2 * MARGIN - (rw ? rw + 40 : 0));
    if (right)
        gfxText(&g_font_small, SCREEN_W - MARGIN - rw, HEADER_H / 2, right, C_DIM, rw);
    gfxRect(0, HEADER_H - 3, SCREEN_W, 3, C_ACCENT);
}

static void drawFooter(const char* hints) {
    gfxRect(0, FOOTER_Y, SCREEN_W, 1, C_LINE);
    gfxHints(SCREEN_W / 2, (FOOTER_Y + SCREEN_H) / 2, hints, true);
}

/// A pill with an icon and text. Returns its width; with draw false only
/// measures.
static int badge(int x, int cy, u32 icon, const char* text, u32 bg, u32 fg, u32 icon_color, bool draw) {
    const int h = 40, pad = 16;
    const int iw = icon ? 22 : 0; // g_font_icon_small's size.
    const int w = pad + (icon ? iw + 8 : 0) + gfxTextWidth(&g_font_body, text) + pad + 2;
    if (!draw)
        return w;
    gfxRound(x, cy - h / 2, w, h, h / 2, bg);
    int tx = x + pad;
    if (icon)
        tx += gfxIcon(&g_font_icon_small, icon, tx, cy, icon_color) + 8;
    gfxText(&g_font_body, tx, cy, text, fg, 0);
    return w;
}

/// The game's icon, or a colored tile with a gamepad while there is none.
static void drawGameIcon(Game* g, int x, int y, int s, int r) {
    const u32* px = gameIcon(&g_games, g);
    if (px) {
        gfxImage(px, ICON_SIZE, ICON_SIZE, x, y, s, s, r);
        return;
    }
    static const u32 tops[] = {0x8E5CF7, 0x16B3C9, 0xFF8A4C, 0x3D8BF2, 0x4CB963, 0xE5487A};
    static const u32 bottoms[] = {0x5A2DC2, 0x0C6F86, 0xD9453B, 0x1A4FB8, 0x23804A, 0x9C1F57};
    const unsigned i = (unsigned)((g->id >> 16) ^ (g->id >> 40) ^ g->id) % 6;
    paintGradient(gfxCanvas(), x, y, s, s, r, PAINT_HEX(tops[i]), PAINT_HEX(bottoms[i]));
    const PaintFont* f = s >= 120 ? &g_font_icon_big : s >= 60 ? &g_font_icon : &g_font_icon_small;
    char glyph[5];
    paintUtf8(ICON_GAMEPAD, glyph);
    const int w = gfxTextWidth(f, glyph);
    gfxIcon(f, ICON_GAMEPAD, x + (s - w) / 2, y + s / 2, PAINT_RGBA(255, 255, 255, 190));
}

static void drawPanel(const char* title, const char* text, const char* hints) {
    const int w = 800, pad = 36, line = 33;
    const int text_h = gfxTextWrapped(&g_font_body, 0, 0, w - 2 * pad, line, text, C_BODY, 12, false);
    const int h = pad + 40 + 18 + text_h + (hints ? 28 + 40 : 0) + pad;
    const int x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    gfxRound(x, y, w, h, 22, C_SURFACE);
    gfxOutline(x, y, w, h, 22, 1, C_LINE);
    gfxText(&g_font_heading, x + pad, y + pad + 18, title, C_TEXT, w - 2 * pad);
    gfxTextWrapped(&g_font_body, x + pad, y + pad + 40 + 18, w - 2 * pad, line, text, C_BODY, 12, true);
    if (hints) {
        // Right-aligned: measure by drawing centered far off screen first.
        const int cy = y + h - pad - 20;
        const int hw = gfxHints(-10000, cy, hints, true);
        gfxHints(x + w - pad - hw / 2, cy, hints, true);
    }
}

static void frameWithPanel(const char* title, const char* text, const char* hints) {
    if (!gfxBegin())
        return;
    if (g_redraw) {
        g_redraw(g_redraw_ctx);
        gfxDim();
    }
    drawPanel(title, text, hints);
    gfxEnd();
}

/// Shows a message. With a no label: true for A, false for B.
static bool dialog(const char* title, const char* yes, const char* no, const char* fmt, ...)
    __attribute__((format(printf, 4, 5)));
static bool dialog(const char* title, const char* yes, const char* no, const char* fmt, ...) {
    char text[1024], hints[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (no)
        snprintf(hints, sizeof(hints), "(A) %s     (B) %s", yes, no);
    else
        snprintf(hints, sizeof(hints), "(A) %s", yes);
    // Wait for the button that opened the dialog to be let go of.
    readInput();
    while (!g_quit) {
        readInput();
        if (g_down & HidNpadButton_A)
            return true;
        if (g_down & HidNpadButton_B)
            return no == NULL;
        frameWithPanel(title, text, hints);
    }
    return false;
}

static void progress(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void progress(const char* fmt, ...) {
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    frameWithPanel("Working\xE2\x80\xA6", text, NULL);
}

// ------------------------------------------------------------------- lists

typedef struct {
    int cursor;
    int scroll;
} ListView;

/// Draws one row's content: from x, centered on cy, within w.
typedef void (*RowFn)(int index, int x, int cy, int w, bool selected, void* ctx);

static int visibleRows(int top) {
    return (FOOTER_Y - 12 - top) / ROW_H;
}

static void listNavigate(ListView* v, int count, int top) {
    if (count <= 0) {
        v->cursor = v->scroll = 0;
        return;
    }
    const int page = visibleRows(top);
    if (g_down & KEY_UP)
        v->cursor = v->cursor > 0 ? v->cursor - 1 : count - 1;
    if (g_down & KEY_DOWN)
        v->cursor = v->cursor < count - 1 ? v->cursor + 1 : 0;
    if (g_down & KEY_PAGE_UP)
        v->cursor = v->cursor > page ? v->cursor - page : 0;
    if (g_down & KEY_PAGE_DOWN)
        v->cursor = v->cursor + page < count ? v->cursor + page : count - 1;
    if (v->cursor >= count)
        v->cursor = count - 1;
    if (v->cursor < v->scroll)
        v->scroll = v->cursor;
    if (v->cursor >= v->scroll + page)
        v->scroll = v->cursor - page + 1;
    if (v->scroll > count - page)
        v->scroll = count - page > 0 ? count - page : 0;
}

/// Draws the rows of a list as cards: the selected one raised and outlined.
static void drawListAt(const ListView* v, int count, int x, int top, int w, RowFn row, void* ctx) {
    const int page = visibleRows(top);
    for (int i = 0; i < page && v->scroll + i < count; i++) {
        const int index = v->scroll + i;
        const int y = top + i * ROW_H;
        const bool selected = index == v->cursor;
        if (selected) {
            gfxRound(x, y + 3, w, ROW_H - 6, 12, C_SURFACE_HI);
            gfxOutline(x, y + 3, w, ROW_H - 6, 12, 2, C_ACCENT);
        }
        row(index, x + 20, y + ROW_H / 2, w - 40, selected, ctx);
    }
    if (count > page) {
        const int track = page * ROW_H - 6;
        int bar = track * page / count;
        if (bar < 24)
            bar = 24;
        const int pos = (track - bar) * v->scroll / (count - page);
        gfxRound(x + w + 10, top + 3, 4, track, 2, C_LINE);
        gfxRound(x + w + 10, top + 3 + pos, 4, bar, 2, C_DIM);
    }
}

static void drawList(const ListView* v, int count, int top, RowFn row, void* ctx) {
    drawListAt(v, count, MARGIN - 16, top, SCREEN_W - 2 * MARGIN + 32 - 24, row, ctx);
}

/// An icon and a label, for a row.
static void iconLabel(int x, int cy, int w, u32 icon, u32 icon_color, const char* text, u32 color) {
    const int iw = gfxIcon(&g_font_icon, icon, x, cy, icon_color);
    gfxText(&g_font_body, x + iw + 16, cy, text, color, w - iw - 16);
}

// --------------------------------------------------------------- browser

typedef struct {
    char name[256];
    bool dir;
} BrowseEntry;

typedef struct {
    char dir[FS_MAX_PATH];
    BrowseEntry* entries;
    int count;
    ListView view;
} Browser;

static char g_last_dir[FS_MAX_PATH] = "sdmc:/";

static int compareEntries(const void* a, const void* b) {
    const BrowseEntry* x = a;
    const BrowseEntry* y = b;
    if (x->dir != y->dir)
        return x->dir ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

static void browserLoad(Browser* b) {
    b->count = 0;
    b->view = (ListView){0, 0};
    DIR* d = opendir(b->dir);
    if (!d)
        return;
    struct dirent* e;
    while ((e = readdir(d)) && b->count < 2048) {
        if (e->d_name[0] == '.')
            continue;
        char path[FS_MAX_PATH];
        snprintf(path, sizeof(path), "%s%s%s", b->dir, b->dir[strlen(b->dir) - 1] == '/' ? "" : "/",
                 e->d_name);
        const bool dir = dirExists(path);
        const size_t n = strlen(e->d_name);
        if (!dir && (n < 5 || strcasecmp(e->d_name + n - 4, ".txt") != 0))
            continue;
        snprintf(b->entries[b->count].name, sizeof(b->entries[0].name), "%s", e->d_name);
        b->entries[b->count].dir = dir;
        b->count++;
    }
    closedir(d);
    qsort(b->entries, (size_t)b->count, sizeof(BrowseEntry), compareEntries);
}

static void browserRow(int index, int x, int cy, int w, bool selected, void* ctx) {
    (void)selected;
    Browser* b = ctx;
    const BrowseEntry* e = &b->entries[index];
    iconLabel(x, cy, w, e->dir ? ICON_FOLDER : ICON_FILE, e->dir ? C_ACCENT : C_DIM, e->name, C_TEXT);
}

static void browserDraw(void* ctx) {
    Browser* b = ctx;
    drawHeader("Choose a cheat file", b->dir);
    if (!b->count)
        gfxText(&g_font_body, MARGIN, LIST_TOP + ROW_H / 2, "No folders or .txt files here.", C_DIM, 0);
    drawList(&b->view, b->count, LIST_TOP, browserRow, b);
    drawFooter("(A) Open     (B) Up a folder     (X) Cancel");
}

/// Lets the user pick a .txt file on the SD card.
static bool browse(char* out, size_t out_size) {
    Browser* b = calloc(1, sizeof(Browser));
    if (!b)
        return false;
    b->entries = calloc(2048, sizeof(BrowseEntry));
    if (!b->entries) {
        free(b);
        return false;
    }
    snprintf(b->dir, sizeof(b->dir), "%s", dirExists(g_last_dir) ? g_last_dir : "sdmc:/");
    browserLoad(b);
    void (*prev)(void*) = g_redraw;
    void* prev_ctx = g_redraw_ctx;
    g_redraw = browserDraw;
    g_redraw_ctx = b;
    bool picked = false;
    while (!g_quit) {
        readInput();
        listNavigate(&b->view, b->count, LIST_TOP);
        if (g_down & HidNpadButton_X)
            break;
        if (g_down & HidNpadButton_B) {
            if (!strcmp(b->dir, "sdmc:/"))
                break;
            char* slash = strrchr(b->dir, '/');
            if (slash && slash > strchr(b->dir, '/'))
                *slash = '\0';
            else
                snprintf(b->dir, sizeof(b->dir), "sdmc:/");
            browserLoad(b);
        } else if ((g_down & HidNpadButton_A) && b->count) {
            const BrowseEntry* e = &b->entries[b->view.cursor];
            char path[FS_MAX_PATH];
            snprintf(path, sizeof(path), "%s%s%s", b->dir,
                     b->dir[strlen(b->dir) - 1] == '/' ? "" : "/", e->name);
            if (e->dir) {
                snprintf(b->dir, sizeof(b->dir), "%s", path);
                browserLoad(b);
            } else {
                snprintf(out, out_size, "%s", path);
                snprintf(g_last_dir, sizeof(g_last_dir), "%s", b->dir);
                picked = true;
                break;
            }
        }
        if (gfxBegin()) {
            browserDraw(b);
            gfxEnd();
        }
    }
    g_redraw = prev;
    g_redraw_ctx = prev_ctx;
    free(b->entries);
    free(b);
    return picked;
}

// ------------------------------------------------------------ game picker

typedef struct {
    ListView view;
    const char* title;
} Picker;

static void pickerRow(int index, int x, int cy, int w, bool selected, void* ctx) {
    (void)selected;
    (void)ctx;
    Game* g = &g_games.items[index];
    drawGameIcon(g, x, cy - 20, 40, 8);
    char id[20];
    snprintf(id, sizeof(id), "%016lX", g->id);
    const int iw = gfxTextWidth(&g_font_small, id);
    gfxText(&g_font_body, x + 56, cy, g->name, g->installed ? C_TEXT : C_DIM, w - 56 - iw - 32);
    gfxText(&g_font_small, x + w - iw, cy, id, C_DIM, 0);
}

static void pickerDraw(void* ctx) {
    Picker* p = ctx;
    drawHeader(p->title, NULL);
    drawList(&p->view, (int)g_games.count, LIST_TOP, pickerRow, p);
    drawFooter("(A) Choose     (B) Cancel");
}

static Game* pickGame(const char* title) {
    Picker p = {{0, 0}, title};
    void (*prev)(void*) = g_redraw;
    void* prev_ctx = g_redraw_ctx;
    g_redraw = pickerDraw;
    g_redraw_ctx = &p;
    Game* chosen = NULL;
    while (!g_quit) {
        readInput();
        iconsFrame();
        listNavigate(&p.view, (int)g_games.count, LIST_TOP);
        if (g_down & HidNpadButton_B)
            break;
        if ((g_down & HidNpadButton_A) && g_games.count) {
            chosen = &g_games.items[p.view.cursor];
            break;
        }
        if (gfxBegin()) {
            pickerDraw(&p);
            gfxEnd();
        }
    }
    g_redraw = prev;
    g_redraw_ctx = prev_ctx;
    return chosen;
}

// ------------------------------------------------------------ the actions

static const char* fileName(const char* path) {
    const char* s = strrchr(path, '/');
    return s ? s + 1 : path;
}

static bool askInsecure(void) {
    return dialog("Secure connection failed", "Retry without the check", "Cancel",
                  "The console could not verify the cheat database's certificate (GitHub). "
                  "Its certificate store may be missing the authority GitHub uses.\n\n"
                  "You can retry without the check for the rest of this session. Someone "
                  "on your network could then change the cheats you download.");
}

/// Installs a cheat file picked on the SD card, for a game (or the one the
/// file names, or one the user picks).
static void installFromSd(Game* game) {
    char path[FS_MAX_PATH];
    if (!browse(path, sizeof(path)))
        return;
    CheatFileInfo info;
    char error[160];
    if (!cheatFileIdentify(path, &info, error, sizeof(error))) {
        dialog("Cannot use this file", "OK", NULL, "%s\n\n%s", fileName(path), error);
        return;
    }
    if (!game && info.tid) {
        game = gamesFind(&g_games, info.tid);
        if (!game && (info.tid >> 56) == 0x04)
            game = gamesFind(&g_games, (info.tid & 0x00FFFFFFFFFFFFFFull) | 0x0100000000000000ull);
        if (!game)
            game = gamesAdd(&g_games, info.tid);
    }
    if (!game) {
        game = pickGame("Which game is this cheat file for?");
        if (!game)
            return;
    } else if (info.tid && info.tid != game->id && info.tid != switch2Id(game->id)) {
        if (!dialog("Different game?", "Install anyway", "Cancel",
                    "This file says it is for title %016lX, not %s (%016lX).", info.tid,
                    game->name, game->id))
            return;
    }

    progress("Reading the installed version of %s...", game->name);
    gameDetectBuildId(game);
    const char* bid = info.bid[0] ? info.bid : game->bid;
    if (!bid[0]) {
        dialog("Which version is this file for?", "OK", NULL,
               "Cheat files are named after the game version's build ID, and this one does not "
               "say which it is for. The installed version could not be read either (%s).\n\n"
               "Install KaiCheat for the game and start it once: then this app knows the build "
               "ID. Or rename the file to <build ID>.txt.",
               game->bid_error[0] ? game->bid_error : "unknown");
        return;
    }
    if (info.bid[0] && game->bid[0] && strcasecmp(info.bid, game->bid) != 0) {
        if (!dialog("For another version", "Install anyway", "Cancel",
                    "This file is for build %s, but your %s is build %s. Cheats for another "
                    "version usually do nothing, and can crash the game.\n\nIf you install it, "
                    "KaiCheat will only use it if the game is updated to that build.",
                    info.bid, game->name, game->bid))
            return;
    }
    if (!dialog("Install cheats", "Install", "Cancel",
                "%s\n%u cheat(s)%s%s\n\nfor %s (%016lX), saved as %s.txt. KaiCheat will be "
                "installed for the game too.",
                fileName(path), info.cheats, info.title[0] ? ", first entry: " : "", info.title,
                game->name, game->id, bid))
        return;
    if (installCheatFile(path, game->id, bid, error, sizeof(error))) {
        gameRefresh(game);
        dialog("Installed", "OK", NULL,
               "Start %s, then press L + D-Pad Down + R-Stick (click) to open the cheat menu.",
               game->name);
    } else {
        dialog("Install failed", "OK", NULL, "%s", error);
    }
}

static void downloadOne(Game* game) {
    bool overwrite = false;
    for (;;) {
        progress("Downloading cheats for %s...", game->name);
        u32 count = 0;
        char message[512];
        const DownloadResult r = downloadCheats(game, overwrite, &count, message, sizeof(message));
        if (r == Download_Exists) {
            if (!dialog("Replace the cheat file?", "Replace", "Keep mine",
                        "%s\nReplace it with the database's cheats? Your on/off choices are kept.",
                        message))
                return;
            overwrite = true;
            continue;
        }
        if (r == Download_Error && g_netHandshakeFailed && !g_netInsecure) {
            if (!askInsecure())
                return;
            g_netInsecure = true;
            continue;
        }
        if (r == Download_Ok)
            dialog("Cheats downloaded", "OK", NULL,
                   "%s\n\nStart %s, then press L + D-Pad Down + R-Stick (click) to open the cheat "
                   "menu.\n\nCheats from switch-cheats-db; all credit to their authors.",
                   message, game->name);
        else
            dialog("No cheats downloaded", "OK", NULL, "%s", message);
        return;
    }
}

static void downloadAll(void) {
    u32 ok = 0, none = 0, other = 0, unknown = 0, exists = 0, failed = 0, done = 0, total = 0;
    for (u32 i = 0; i < g_games.count; i++)
        total += g_games.items[i].installed;
    if (!total) {
        dialog("No games", "OK", NULL, "The system's list of installed games could not be read.");
        return;
    }
    if (!dialog("Download cheats for every game", "Start", "Cancel",
                "Looks up each of your %u installed games in the cheat database and saves the "
                "cheats for the installed version, with KaiCheat. Games that already have a "
                "cheat file for their version are left alone.\n\nPress B during the download to "
                "stop.",
                total))
        return;
    for (u32 i = 0; i < g_games.count && !g_quit; i++) {
        Game* g = &g_games.items[i];
        if (!g->installed)
            continue;
        done++;
        progress("(%u/%u) %s\n\nPress B to stop.", done, total, g->name);
        padUpdate(&g_pad);
        if (padGetButtonsDown(&g_pad) & HidNpadButton_B)
            break;
        u32 count = 0;
        char message[512];
        DownloadResult r = downloadCheats(g, false, &count, message, sizeof(message));
        if (r == Download_Error && g_netHandshakeFailed && !g_netInsecure) {
            if (!askInsecure())
                return;
            g_netInsecure = true;
            r = downloadCheats(g, false, &count, message, sizeof(message));
        }
        switch (r) {
            case Download_Ok: ok++; break;
            case Download_NoCheats: none++; break;
            case Download_NoCheatsForBuild: other++; break;
            case Download_NoBuildId: unknown++; break;
            case Download_Exists: exists++; break;
            default:
                failed++;
                if (failed == 3 && ok == 0 && !dialog("Downloads are failing", "Keep going", "Stop",
                                                      "%s", message))
                    i = g_games.count;
                break;
        }
    }
    dialog("Done", "OK", NULL,
           "Cheats saved: %u game(s)\nAlready had cheats: %u\nNot in the database: %u\n"
           "Only for other versions: %u\nVersion unknown: %u\nFailed: %u\n\n"
           "Cheats from switch-cheats-db; all credit to their authors.",
           ok, exists, none, other, unknown, failed);
}

static void setUpAll(void) {
    u32 count = 0, failed = 0;
    char error[160] = "";
    for (u32 i = 0; i < g_games.count; i++) {
        Game* g = &g_games.items[i];
        if (!g->cheat_files)
            continue;
        progress("Installing KaiCheat for %s...", g->name);
        if (installModule(g->id, error, sizeof(error)))
            count++;
        else
            failed++;
        gameRefresh(g);
    }
    if (!count && !failed)
        dialog("Nothing to do", "OK", NULL,
               "No game has cheat files in kaihen/contents or atmosphere/contents yet.");
    else
        dialog("KaiCheat installed", "OK", NULL,
               "KaiCheat is installed (and up to date) for %u game(s) with cheats.%s%s", count,
               failed ? "\n\nFailed: " : "", failed ? error : "");
}

#define CPU_STOCK_HZ 1100000000u
#define CPU_BOOST_MARKER "sdmc:/kaihen/kaicheat/cpu_boosted"

/// Shows the CPU clock, and puts it back to stock if CPU boost left it raised.
static void cpuClockAction(void) {
    Result rc = clkrstInitialize();
    if (R_FAILED(rc)) {
        appLog("clkrstInitialize: 0x%x", rc);
        dialog("CPU clock", "OK", NULL, "The clock service could not be opened (0x%x).", rc);
        return;
    }
    ClkrstSession s;
    rc = clkrstOpenSession(&s, PcvModuleId_CpuBus, 3);
    if (R_FAILED(rc)) {
        clkrstExit();
        appLog("clkrstOpenSession: 0x%x", rc);
        dialog("CPU clock", "OK", NULL, "The CPU clock could not be opened (0x%x).", rc);
        return;
    }
    u32 hz = 0;
    clkrstGetClockRate(&s, &hz);
    const bool marked = fileExists(CPU_BOOST_MARKER);
    appLog("CPU clock %u MHz, boost marker %d", hz / 1000000, marked);
    if (dialog("CPU clock", "Reset to stock", "Close",
               "The CPU runs at %u MHz. Stock for Switch 1 games is %u MHz.\n\n%s"
               "Reset puts it back to %u MHz now. A game with CPU boost on raises it again "
               "when it starts.",
               hz / 1000000, CPU_STOCK_HZ / 1000000,
               marked ? "KaiCheat's CPU boost left it raised. " : "",
               CPU_STOCK_HZ / 1000000)) {
        rc = clkrstSetClockRate(&s, CPU_STOCK_HZ);
        clkrstGetClockRate(&s, &hz);
        remove(CPU_BOOST_MARKER);
        appLog("CPU clock reset: 0x%x, now %u MHz", rc, hz / 1000000);
        dialog("CPU clock", "OK", NULL, R_SUCCEEDED(rc) ? "The CPU now runs at %u MHz."
                                                         : "The reset failed; the CPU runs at %u MHz.",
               hz / 1000000);
    }
    clkrstCloseSession(&s);
    clkrstExit();
}

// --------------------------------------------------------- cheat entries

typedef struct {
    char (*names)[64];
    u32 count;
    ListView view;
    const char* title;
} Entries;

static void entriesRow(int index, int x, int cy, int w, bool selected, void* ctx) {
    (void)selected;
    Entries* e = ctx;
    gfxText(&g_font_body, x, cy, e->names[index], C_TEXT, w);
}

static void entriesDraw(void* ctx) {
    Entries* e = ctx;
    char right[32];
    snprintf(right, sizeof(right), "%u entries", e->count);
    drawHeader(e->title, right);
    drawList(&e->view, (int)e->count, LIST_TOP, entriesRow, e);
    drawFooter("(B) Back     Cheats are turned on and off in the game's KaiCheat menu.");
}

static void showEntries(const char* path) {
    Entries e = {0};
    e.names = calloc(1024, 64);
    if (!e.names)
        return;
    e.count = cheatFileNames(path, e.names, 1024);
    e.title = fileName(path);
    while (!g_quit) {
        readInput();
        listNavigate(&e.view, (int)e.count, LIST_TOP);
        if (g_down & HidNpadButton_B)
            break;
        if (gfxBegin()) {
            entriesDraw(&e);
            gfxEnd();
        }
    }
    free(e.names);
}

// ------------------------------------------------------------ one game

enum { GameAction_Download, GameAction_InstallFile, GameAction_Module, GameAction_Count };

typedef struct {
    Game* game;
    CheatFileEntry files[32];
    u32 file_count;
    bool outdated;
    ListView view;
} GameScreen;

#define GAME_ICON 232
#define GAME_LIST_X (MARGIN + GAME_ICON + 40)
#define GAME_LIST_TOP (HEADER_H + 24)

static void gameScreenLoad(GameScreen* s) {
    gameRefresh(s->game);
    s->file_count = listCheatFiles(s->game->id, s->files, ARRAY_SIZE(s->files));
    if (s->file_count > ARRAY_SIZE(s->files))
        s->file_count = ARRAY_SIZE(s->files);
    s->outdated = s->game->module && moduleOutdated(s->game->id);
}

static void gameRow(int index, int x, int cy, int w, bool selected, void* ctx) {
    (void)selected;
    GameScreen* s = ctx;
    const Game* g = s->game;
    if (index == GameAction_Download) {
        iconLabel(x, cy, w, ICON_CLOUD, C_ACCENT, "Download cheats from the internet", C_TEXT);
        return;
    }
    if (index == GameAction_InstallFile) {
        iconLabel(x, cy, w, ICON_FOLDER, C_ACCENT, "Install a cheat file from the SD card", C_TEXT);
        return;
    }
    if (index == GameAction_Module) {
        if (!g->module)
            iconLabel(x, cy, w, ICON_MODULE, C_ACCENT, "Install KaiCheat for this game", C_TEXT);
        else if (s->outdated)
            iconLabel(x, cy, w, ICON_SYNC, C_WARN, "Update KaiCheat for this game", C_TEXT);
        else
            iconLabel(x, cy, w, ICON_DELETE, C_DIM, "Remove KaiCheat from this game", C_TEXT);
        return;
    }
    const CheatFileEntry* f = &s->files[index - GameAction_Count];
    char label[300];
    snprintf(label, sizeof(label), "%s%s", fileName(f->path), f->atmosphere ? "  (atmosphere)" : "");
    int right = 0;
    if (f->bid[0] && g->bid[0]) {
        const bool mine = !strcasecmp(f->bid, g->bid);
        const char* t = mine ? "Your version" : "Another version";
        right = gfxTextWidth(&g_font_small, t);
        gfxText(&g_font_small, x + w - right, cy, t, mine ? C_GOOD : C_WARN, 0);
    }
    iconLabel(x, cy, w - right - 24, ICON_FILE, C_DIM, label, C_TEXT);
}

static void gameDraw(void* ctx) {
    GameScreen* s = ctx;
    Game* g = s->game;
    char line[256], id[20];
    snprintf(id, sizeof(id), "%016lX", g->id);
    drawHeader(g->name, id);

    // The left column: icon, version, status.
    const int x = MARGIN;
    int y = HEADER_H + 28;
    drawGameIcon(g, x, y, GAME_ICON, 18);
    y += GAME_ICON + 26;
    if (g->version[0] || g->version_number)
        snprintf(line, sizeof(line), "Version %s%s(%u)", g->version, g->version[0] ? " " : "",
                 g->version_number);
    else
        snprintf(line, sizeof(line), "%s", g->installed ? "Version unknown" : "Not installed");
    gfxText(&g_font_small, x, y, line, C_DIM, GAME_ICON);
    y += 28;
    static const char* const sources[] = {"", "read from the game", "seen by KaiCheat",
                                          "from the cheat database"};
    if (g->bid[0]) {
        snprintf(line, sizeof(line), "Build %s", g->bid);
        gfxText(&g_font_small, x, y, line, C_DIM, GAME_ICON);
        y += 24;
        gfxText(&g_font_small, x, y, sources[g->bid_source], C_DIM, GAME_ICON);
    } else {
        gfxText(&g_font_small, x, y, "Build unknown", C_WARN, GAME_ICON);
        y += 24;
        if (g->bid_error[0])
            gfxText(&g_font_small, x, y, g->bid_error, C_DIM, GAME_ICON);
    }
    y += 44;
    if (!g->module)
        badge(x, y, ICON_WARNING, "Not installed", C_SURFACE, C_TEXT, C_WARN, true);
    else if (s->outdated)
        badge(x, y, ICON_SYNC, "Older version", C_SURFACE, C_TEXT, C_WARN, true);
    else
        badge(x, y, ICON_CHECK_CIRCLE, "KaiCheat", C_GOOD_BG, C_TEXT, C_TEXT, true);

    drawListAt(&s->view, GameAction_Count + (int)s->file_count, GAME_LIST_X, GAME_LIST_TOP,
               SCREEN_W - GAME_LIST_X - MARGIN, gameRow, s);
    drawFooter(s->view.cursor >= GameAction_Count ? "(A) Show cheats     (Y) Delete file     (B) Back"
                                                   : "(A) Select     (B) Back");
}

static void gameScreen(Game* game) {
    GameScreen* s = calloc(1, sizeof(GameScreen));
    if (!s)
        return;
    s->game = game;
    void (*prev)(void*) = g_redraw;
    void* prev_ctx = g_redraw_ctx;
    g_redraw = gameDraw;
    g_redraw_ctx = s;
    if (!game->bid_tried) {
        progress("Reading the installed version of %s...", game->name);
        gameDetectBuildId(game);
    }
    gameScreenLoad(s);
    while (!g_quit) {
        readInput();
        iconsFrame();
        const int count = GameAction_Count + (int)s->file_count;
        listNavigate(&s->view, count, GAME_LIST_TOP);
        if (g_down & HidNpadButton_B)
            break;
        const int c = s->view.cursor;
        char error[160];
        if (g_down & HidNpadButton_A) {
            if (c == GameAction_Download) {
                downloadOne(game);
            } else if (c == GameAction_InstallFile) {
                installFromSd(game);
            } else if (c == GameAction_Module) {
                if (!game->module || s->outdated) {
                    if (installModule(game->id, error, sizeof(error)))
                        dialog("KaiCheat installed", "OK", NULL,
                               "KaiCheat will load the next time %s starts.%s", game->name,
                               game->cheat_files ? ""
                                                 : "\n\nThe game has no cheat file yet: download "
                                                   "one, or install one from the SD card.");
                    else
                        dialog("Install failed", "OK", NULL, "%s", error);
                } else if (dialog("Remove KaiCheat?", "Remove", "Cancel",
                                  "KaiCheat will no longer load in %s. Its cheat files stay on "
                                  "the SD card.",
                                  game->name)) {
                    if (!removeModule(game->id, error, sizeof(error)))
                        dialog("Remove failed", "OK", NULL, "%s", error);
                }
            } else {
                showEntries(s->files[c - GameAction_Count].path);
            }
            gameScreenLoad(s);
        } else if ((g_down & HidNpadButton_Y) && c >= GameAction_Count) {
            const char* path = s->files[c - GameAction_Count].path;
            if (dialog("Delete cheat file?", "Delete", "Cancel", "%s", path)) {
                if (remove(path) != 0)
                    dialog("Delete failed", "OK", NULL, "Cannot delete %s", path);
                gameScreenLoad(s);
            }
        }
        if (gfxBegin()) {
            gameDraw(s);
            gfxEnd();
        }
    }
    g_redraw = prev;
    g_redraw_ctx = prev_ctx;
    free(s);
}

// ----------------------------------------------------------- the games

enum {
    HomeAction_DownloadAll,
    HomeAction_InstallFile,
    HomeAction_SetUpAll,
    HomeAction_CpuClock,
    HomeAction_Count
};

static const struct {
    u32 icon;
    const char* label;
} g_home_actions[HomeAction_Count] = {
    {ICON_DOWNLOAD, "Download all"},
    {ICON_FOLDER, "Install file"},
    {ICON_MODULE, "Set up all"},
    {ICON_CHIP, "CPU clock"},
};

typedef struct {
    int cursor;  ///< The selected game.
    float pos;   ///< Where the carousel is, moving towards cursor.
    bool top;    ///< The buttons at the top have the focus.
    int action;  ///< The selected button.
} Home;

#define TILE 204
#define TILE_SELECTED 244
#define TILE_STEP 254
#define CAROUSEL_CY 292

static void homeButtons(const Home* h) {
    int bx = SCREEN_W - 24;
    for (int i = HomeAction_Count - 1; i >= 0; i--) {
        const int lw = gfxTextWidth(&g_font_body, g_home_actions[i].label);
        const int bw = 14 + 28 + 8 + lw + 16;
        bx -= bw;
        const bool selected = h->top && h->action == i;
        gfxRound(bx, 20, bw, 52, 12, selected ? C_SURFACE_HI : C_SURFACE);
        if (selected)
            gfxOutline(bx, 20, bw, 52, 12, 3, C_ACCENT);
        gfxIcon(&g_font_icon, g_home_actions[i].icon, bx + 14, 46, C_ACCENT);
        gfxText(&g_font_body, bx + 14 + 28 + 8, 46, g_home_actions[i].label, C_TEXT, 0);
        bx -= 10;
    }
}

/// Text centered on x, clipped to max_w.
static void textCentered(const PaintFont* f, int x, int cy, const char* s, u32 color, int max_w) {
    int w = gfxTextWidth(f, s);
    if (w > max_w)
        w = max_w;
    gfxText(f, x - w / 2, cy, s, color, max_w);
}

/// The app's name, "KaiCheat" in the accent color. Returns its width.
static int drawAppName(int x, int cy) {
    const int w = gfxText(&g_font_title, x, cy, "KaiCheat", C_ACCENT, 0) + 12;
    return w + gfxText(&g_font_title, x + w, cy, "Manager", C_TEXT, 0);
}

/// The loading screen: the logo, the app's name and what is happening.
static void splash(const char* status) {
    if (!gfxBegin())
        return;
    int size = 0;
    const u32* logo = logoImage(true, &size);
    if (logo)
        gfxImage(logo, size, size, (SCREEN_W - size) / 2, 250 - size / 2, size, size, 0);
    const int w = drawAppName(-10000, -10000);
    drawAppName((SCREEN_W - w) / 2, 418);
    textCentered(&g_font_body, SCREEN_W / 2, 476, status, C_DIM, 1000);
    textCentered(&g_font_small, SCREEN_W / 2, SCREEN_H - 36, "Version " KC_VERSION, C_DIM, 400);
    gfxEnd();
}

static void homeDraw(void* ctx) {
    Home* h = ctx;
    int size = 0, x = 24;
    const u32* logo = logoImage(false, &size);
    if (logo) {
        gfxImage(logo, size, size, x, 46 - size / 2, size, size, 0);
        x += size + 8;
    }
    drawAppName(x, 46);
    homeButtons(h);
    gfxRect(0, HEADER_H - 3, SCREEN_W, 3, C_ACCENT);

    const int count = (int)g_games.count;
    if (!count) {
        textCentered(&g_font_heading, SCREEN_W / 2, CAROUSEL_CY, "No games found", C_TEXT, 1000);
        textCentered(&g_font_body, SCREEN_W / 2, CAROUSEL_CY + 50,
                     "Install a cheat file from the SD card to add one.", C_DIM, 1000);
        drawFooter("(A) Select     (+) Exit");
        return;
    }

    // The carousel: the selected game in the middle, larger.
    const int first = (int)h->pos - 4, last = (int)h->pos + 5;
    for (int i = first; i <= last; i++) {
        if (i < 0 || i >= count)
            continue;
        const float off = (float)i - h->pos;
        float t = 1.f - (off < 0 ? -off : off);
        if (t < 0)
            t = 0;
        const int s = TILE + (int)((TILE_SELECTED - TILE) * t + 0.5f);
        const int cx = SCREEN_W / 2 + (int)(off * TILE_STEP);
        if (cx + s / 2 < -30 || cx - s / 2 > SCREEN_W + 30)
            continue;
        const int x = cx - s / 2, y = CAROUSEL_CY - s / 2;
        Game* g = &g_games.items[i];
        drawGameIcon(g, x, y, s, 16);
        if (!g->installed)
            gfxRound(x, y, s, s, 16, PAINT_RGBA(0x1E, 0x1F, 0x22, 150));
        if (i == h->cursor && !h->top)
            gfxOutline(x - 11, y - 11, s + 22, s + 22, 27, 6, C_ACCENT);
    }

    // The selected game.
    Game* g = &g_games.items[h->cursor];
    textCentered(&g_font_heading, SCREEN_W / 2, 462, g->name, C_TEXT, 1100);
    struct {
        u32 icon;
        char text[48];
        u32 bg, fg, icon_color;
    } badges[2];
    int n = 0;
    if (g->module)
        badges[n++] = (typeof(badges[0])){ICON_CHECK_CIRCLE, "KaiCheat installed", C_GOOD_BG, C_TEXT, C_TEXT};
    else if (g->cheat_files)
        badges[n++] = (typeof(badges[0])){ICON_WARNING, "KaiCheat not installed", C_SURFACE, C_TEXT, C_WARN};
    if (g->cheat_files) {
        badges[n] = (typeof(badges[0])){ICON_FILE, "", C_SURFACE, C_TEXT, C_TEXT};
        snprintf(badges[n].text, sizeof(badges[n].text), "%u cheat file%s", g->cheat_files,
                 g->cheat_files == 1 ? "" : "s");
        n++;
    } else {
        badges[n++] = (typeof(badges[0])){ICON_CLOUD, "No cheats yet", C_SURFACE, C_DIM, C_DIM};
    }
    int total = 12 * (n - 1);
    for (int i = 0; i < n; i++)
        total += badge(0, 0, badges[i].icon, badges[i].text, 0, 0, 0, false);
    int bx = SCREEN_W / 2 - total / 2;
    for (int i = 0; i < n; i++)
        bx += badge(bx, 516, badges[i].icon, badges[i].text, badges[i].bg, badges[i].fg,
                    badges[i].icon_color, true) + 12;
    char line[160];
    if (g->installed)
        snprintf(line, sizeof(line), "%s%s  \xC2\xB7  %016lX", g->version[0] ? "Version " : "",
                 g->version[0] ? g->version : "Version unknown", g->id);
    else
        snprintf(line, sizeof(line), "Not installed  \xC2\xB7  %016lX", g->id);
    textCentered(&g_font_small, SCREEN_W / 2, 566, line, C_DIM, 1000);
    char pos[24];
    snprintf(pos, sizeof(pos), "%d / %d", h->cursor + 1, count);
    gfxText(&g_font_small, SCREEN_W - MARGIN - gfxTextWidth(&g_font_small, pos), 610, pos, C_DIM, 0);

    drawFooter(h->top ? "(A) Select     (+) Exit" : "(A) Open     (Y) Download cheats     (+) Exit");
}

static void homeAction(int action) {
    if (action == HomeAction_DownloadAll)
        downloadAll();
    else if (action == HomeAction_InstallFile)
        installFromSd(NULL);
    else if (action == HomeAction_SetUpAll)
        setUpAll();
    else if (action == HomeAction_CpuClock)
        cpuClockAction();
}

static void homeScreen(void) {
    static Home h;
    g_redraw = homeDraw;
    g_redraw_ctx = &h;
    h.top = g_games.count == 0;
    if (!g_games.system_list)
        dialog("Installed games unavailable", "OK", NULL,
               "The system's list of installed games could not be read, so only games with "
               "folders on the SD card are listed. Installing a cheat file from the SD card "
               "still works. See %s/log.txt.",
               APP_DIR);
    while (!g_quit) {
        readInput();
        iconsFrame();
        const int count = (int)g_games.count;
        if (g_down & HidNpadButton_Plus)
            break;
        if (h.top) {
            if (g_down & KEY_LEFT)
                h.action = (h.action + HomeAction_Count - 1) % HomeAction_Count;
            if (g_down & KEY_RIGHT)
                h.action = (h.action + 1) % HomeAction_Count;
            if ((g_down & (KEY_DOWN | HidNpadButton_B)) && count)
                h.top = false;
            if (g_down & HidNpadButton_A)
                homeAction(h.action);
        } else if (count) {
            if ((g_down & KEY_LEFT) && h.cursor > 0)
                h.cursor--;
            if ((g_down & KEY_RIGHT) && h.cursor < count - 1)
                h.cursor++;
            if (g_down & HidNpadButton_L)
                h.cursor = h.cursor > 5 ? h.cursor - 5 : 0;
            if (g_down & HidNpadButton_R)
                h.cursor = h.cursor + 5 < count ? h.cursor + 5 : count - 1;
            if (g_down & KEY_UP)
                h.top = true;
            if (g_down & HidNpadButton_A)
                gameScreen(&g_games.items[h.cursor]);
            else if (g_down & HidNpadButton_Y)
                downloadOne(&g_games.items[h.cursor]);
        }
        if (h.cursor >= (int)g_games.count)
            h.cursor = g_games.count ? (int)g_games.count - 1 : 0;
        // Ease towards the selected game.
        const float d = (float)h.cursor - h.pos;
        h.pos = (d < 0.01f && d > -0.01f) ? (float)h.cursor : h.pos + d * 0.3f;
        if (gfxBegin()) {
            homeDraw(&h);
            gfxEnd();
        }
    }
}

int main(int argc, char** argv) {
    (void)argc;
    (void)argv;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&g_pad);
    logOpen();
    if (!gfxInit()) {
        appLog("no framebuffer");
        logClose();
        return 1;
    }
    splash("Loading your games\xE2\x80\xA6");
    gamesLoad(&g_games);
    homeScreen();
    gamesFree(&g_games);
    netExit();
    nsExit();
    gfxExit();
    logClose();
    return 0;
}

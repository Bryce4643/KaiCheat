// SPDX-License-Identifier: GPL-2.0-only
// The games: what the system has installed, plus title folders on the SD
// card.
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

Game* gamesFind(GameList* list, u64 id) {
    for (u32 i = 0; i < list->count; i++)
        if (list->items[i].id == id)
            return &list->items[i];
    return NULL;
}

Game* gamesAdd(GameList* list, u64 id) {
    Game* g = gamesFind(list, id);
    if (g)
        return g;
    if (list->count == list->capacity) {
        const u32 cap = list->capacity ? list->capacity * 2 : 64;
        Game* items = realloc(list->items, cap * sizeof(Game));
        if (!items)
            return NULL;
        list->items = items;
        list->capacity = cap;
    }
    g = &list->items[list->count++];
    memset(g, 0, sizeof(*g));
    g->id = id;
    snprintf(g->name, sizeof(g->name), "Title %016lX", id);
    return g;
}

void gamesFree(GameList* list) {
    for (u32 i = 0; i < list->count; i++)
        iconsFree(&list->items[i]);
    free(list->items);
    memset(list, 0, sizeof(*list));
}

static int compareGames(const void* a, const void* b) {
    const Game* x = a;
    const Game* y = b;
    if (x->installed != y->installed)
        return x->installed ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

void gamesSort(GameList* list) {
    qsort(list->items, list->count, sizeof(Game), compareGames);
}

/// The first non-empty name in the control data. Since 21.0.0 the names
/// can be stored DEFLATE-compressed.
static void controlName(const NacpStruct* nacp, char* out, size_t size) {
    static NacpLanguageEntry entries[32];
    const NacpLanguageEntry* list = nacp->lang_data.lang;
    u32 count = 16;
    if (nacp->titles_data_format == 1) {
        z_stream z;
        memset(&z, 0, sizeof(z));
        memset(entries, 0, sizeof(entries));
        z.next_in = (Bytef*)nacp->lang_data.compressed_data.buffer;
        z.avail_in = nacp->lang_data.compressed_data.buffer_size;
        if (z.avail_in > sizeof(nacp->lang_data.compressed_data.buffer))
            z.avail_in = sizeof(nacp->lang_data.compressed_data.buffer);
        z.next_out = (Bytef*)entries;
        z.avail_out = sizeof(entries);
        if (inflateInit2(&z, -15) == Z_OK) {
            inflate(&z, Z_FINISH);
            inflateEnd(&z);
        }
        list = entries;
        count = 32;
    }
    for (u32 i = 0; i < count; i++) {
        if (list[i].name[0]) {
            snprintf(out, size, "%.*s", (int)sizeof(list[i].name), list[i].name);
            return;
        }
    }
}

/// Switch 2 games have 04 title IDs. KaiCheat runs Switch 1 games only, so
/// they are left out. (A Switch 1 game's Switch 2 Edition folder, 04 too,
/// is handled with its 01 title.)
static bool isSwitch2Game(u64 id) {
    return (id >> 56) == 0x04;
}

static void loadSystemGames(GameList* list) {
    Result rc = nsInitialize();
    if (R_FAILED(rc)) {
        appLog("ns: 0x%x; listing the SD card only", rc);
        return;
    }
    NsApplicationControlData* control = malloc(sizeof(*control));
    NsApplicationRecord records[32];
    s32 offset = 0, count = 0;
    u32 skipped = 0;
    while (R_SUCCEEDED(rc = nsListApplicationRecord(records, ARRAY_SIZE(records), offset, &count)) &&
           count > 0) {
        list->system_list = true;
        for (s32 i = 0; i < count; i++) {
            if (isSwitch2Game(records[i].application_id)) {
                skipped++;
                continue;
            }
            Game* g = gamesAdd(list, records[i].application_id);
            if (!g)
                continue;
            g->installed = true;
            u64 size = 0;
            if (control && R_SUCCEEDED(nsGetApplicationControlData(
                               NsApplicationControlSource_Storage, g->id, control,
                               sizeof(*control), &size)) &&
                size >= sizeof(control->nacp)) {
                controlName(&control->nacp, g->name, sizeof(g->name));
                if (size > sizeof(control->nacp) && !g->icon_jpeg) {
                    const u32 n = (u32)(size - sizeof(control->nacp));
                    g->icon_jpeg = malloc(n);
                    if (g->icon_jpeg) {
                        memcpy(g->icon_jpeg, control->icon, n);
                        g->icon_jpeg_size = n;
                    }
                }
                snprintf(g->version, sizeof(g->version), "%.*s",
                         (int)sizeof(control->nacp.display_version), control->nacp.display_version);
            }
            installedVersion(g->id, &g->version_number);
        }
        offset += count;
    }
    if (R_FAILED(rc))
        appLog("ns ListApplicationRecord: 0x%x", rc);
    free(control);
    appLog("ns: %u game(s), %u Switch 2 game(s) left out", list->count, skipped);
}

static void addSdTitle(u64 id, void* ctx) {
    GameList* list = ctx;
    // A Switch 2 Edition folder belongs to its Switch 1 title, and a Switch 2
    // game's folder is left out.
    if (isSwitch2Game(id))
        return;
    gamesAdd(list, id);
}

void gamesLoad(GameList* list) {
    loadSystemGames(list);
    forEachSdTitle(addSdTitle, list);
    for (u32 i = 0; i < list->count; i++)
        gameRefresh(&list->items[i]);
    gamesSort(list);
}

/// KaiCheat's menu shows the game's name, which it cannot read itself:
/// games/<id>.name holds it.
static void writeName(u64 id, const char* name) {
    char path[FS_MAX_PATH], old[sizeof(((Game*)0)->name)] = "";
    snprintf(path, sizeof(path), "sdmc:/kaihen/kaicheat/games/%016lX.name", id);
    FILE* f = fopen(path, "rb");
    if (f) {
        const size_t n = fread(old, 1, sizeof(old) - 1, f);
        old[n] = '\0';
        fclose(f);
        if (!strcmp(old, name))
            return;
    }
    makeDirs("sdmc:/kaihen/kaicheat/games");
    f = fopen(path, "wb");
    if (f) {
        fputs(name, f);
        fclose(f);
    }
}

void gameRefresh(Game* game) {
    game->module = moduleInstalled(game->id);
    game->module_04 = switch2Id(game->id) != game->id && moduleInstalled(switch2Id(game->id));
    game->cheat_files = countCheatFiles(game->id);
    if (game->installed && game->module)
        writeName(game->id, game->name);
    if (game->installed && game->module_04)
        writeName(switch2Id(game->id), game->name);
}

void gameDetectBuildId(Game* game) {
    if (game->bid_tried)
        return;
    game->bid_tried = true;
    if (game->installed &&
        buildIdFromCode(game->id, game->bid, game->bid_error, sizeof(game->bid_error))) {
        game->bid_source = BidSource_Code;
        return;
    }
    if (buildIdFromRecord(game->id, game->bid) ||
        buildIdFromRecord(switch2Id(game->id), game->bid)) {
        game->bid_source = BidSource_Seen;
        return;
    }
    game->bid[0] = '\0';
    if (!game->installed)
        snprintf(game->bid_error, sizeof(game->bid_error), "not installed");
}

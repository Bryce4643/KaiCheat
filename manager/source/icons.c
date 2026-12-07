// SPDX-License-Identifier: GPL-2.0-only
// Game icons: each game's JPEG (from its control data) is decoded when it
// is first shown, at most one a frame so that scrolling stays smooth, and
// the least recently shown are freed past MAX_DECODED.
#include "app.h"
#include <stdlib.h>
#include <string.h>

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STB_IMAGE_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#include "stb_image.h"
#pragma GCC diagnostic pop

#define MAX_DECODED 40

static u32 g_clock;
static int g_budget;
static u32 g_decoded;

void iconsFrame(void) {
    g_clock++;
    g_budget = 1;
}

void iconsFree(Game* game) {
    if (game->icon) {
        free(game->icon);
        game->icon = NULL;
        g_decoded--;
    }
    free(game->icon_jpeg);
    game->icon_jpeg = NULL;
    game->icon_jpeg_size = 0;
}

static void evictOldest(GameList* list, const Game* keep) {
    Game* oldest = NULL;
    for (u32 i = 0; i < list->count; i++) {
        Game* g = &list->items[i];
        if (g->icon && g != keep && (!oldest || g->icon_used < oldest->icon_used))
            oldest = g;
    }
    if (oldest) {
        free(oldest->icon);
        oldest->icon = NULL;
        g_decoded--;
    }
}

const u32* gameIcon(GameList* list, Game* game) {
    if (game->icon) {
        game->icon_used = g_clock;
        return game->icon;
    }
    if (!game->icon_jpeg || game->icon_failed || g_budget <= 0)
        return NULL;
    g_budget--;
    int w = 0, h = 0, n = 0;
    u8* px = stbi_load_from_memory(game->icon_jpeg, (int)game->icon_jpeg_size, &w, &h, &n, 4);
    if (!px || w <= 0 || h <= 0) {
        game->icon_failed = true;
        appLog("%016lX: icon not decoded: %s", game->id, stbi_failure_reason());
        free(px);
        return NULL;
    }
    u32* icon = malloc((size_t)ICON_SIZE * ICON_SIZE * 4);
    if (!icon) {
        free(px);
        return NULL;
    }
    if (w == ICON_SIZE && h == ICON_SIZE) {
        memcpy(icon, px, (size_t)ICON_SIZE * ICON_SIZE * 4);
    } else {
        // Nearest neighbour to ICON_SIZE; icons are 256 x 256 anyway.
        const u32* src = (const u32*)px;
        for (int y = 0; y < ICON_SIZE; y++)
            for (int x = 0; x < ICON_SIZE; x++)
                icon[y * ICON_SIZE + x] = src[(y * h / ICON_SIZE) * w + x * w / ICON_SIZE];
    }
    free(px);
    if (g_decoded >= MAX_DECODED)
        evictOldest(list, game);
    game->icon = icon;
    game->icon_used = g_clock;
    g_decoded++;
    return icon;
}

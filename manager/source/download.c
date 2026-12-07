// SPDX-License-Identifier: GPL-2.0-only
// Cheats from switch-cheats-db (github.com/HamletDuFromage/switch-cheats-db),
// a daily mirror of the GBAtemp cheat collection and of
// ChanseyIsTheBest/NX-60FPS-RES-GFX-Cheats. dbparse.c reads its files.
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/// The build ID of a version number, from versions/<TID>.json.
static bool buildIdFromDatabase(u64 id, u32 version, char bid[17], char* error, size_t error_size) {
    char url[256];
    snprintf(url, sizeof(url), DB_BASE "/versions/%016lX.json", id);
    HttpResponse r;
    if (!httpsGet(url, &r, error, error_size))
        return false;
    bool found = false;
    if (r.status == 200) {
        found = dbVersionBuildId(r.body, r.size, version, bid);
        if (!found)
            snprintf(error, error_size, "The database does not know version %u.", version);
    } else {
        snprintf(error, error_size, "The database has no version list for this game.");
    }
    free(r.body);
    return found;
}

DownloadResult downloadCheats(Game* game, bool overwrite, u32* count, char* message,
                              size_t message_size) {
    *count = 0;
    if (!netInit(message, message_size))
        return Download_Error;

    gameDetectBuildId(game);
    if (!game->bid[0] && game->version_number) {
        char error[96];
        if (buildIdFromDatabase(game->id, game->version_number, game->bid, error, sizeof(error))) {
            game->bid_source = BidSource_Database;
            appLog("%016lX: build %s from the database (version %u)", game->id, game->bid,
                   game->version_number);
        } else {
            appLog("%016lX: %s", game->id, error);
            if (g_netHandshakeFailed) {
                snprintf(message, message_size, "%s", error);
                return Download_Error;
            }
        }
    }
    if (!game->bid[0]) {
        snprintf(message, message_size,
                 "Cannot tell which version of the game is installed. Install KaiCheat for it, "
                 "start the game once, then try again.");
        return Download_NoBuildId;
    }

    char dir[FS_MAX_PATH], path[FS_MAX_PATH];
    snprintf(dir, sizeof(dir), CONTENTS_DIR "/%016lX/cheats", game->id);
    snprintf(path, sizeof(path), "%s/%s.txt", dir, game->bid);
    if (!overwrite && fileExists(path)) {
        snprintf(message, message_size, "There is already a cheat file for build %s.", game->bid);
        return Download_Exists;
    }

    char url[256];
    snprintf(url, sizeof(url), DB_BASE "/cheats/%016lX.json", game->id);
    HttpResponse r;
    if (!httpsGet(url, &r, message, message_size))
        return Download_Error;
    if (r.status == 404) {
        free(r.body);
        snprintf(message, message_size, "The database has no cheats for this game.");
        return Download_NoCheats;
    }
    if (r.status != 200) {
        free(r.body);
        snprintf(message, message_size, "The database answered HTTP %d.", r.status);
        return Download_Error;
    }

    // Find our build and join its cheats into one file.
    DbCheats db;
    char* text = dbCheatsForBuild(r.body, r.size, game->bid, &db);
    DownloadResult result = Download_Error;
    *count = db.cheats;
    if (db.bad) {
        snprintf(message, message_size, "The database file could not be read.");
        goto done;
    }
    if (!db.found) {
        snprintf(message, message_size,
                 "The database has cheats for %u other version(s) of this game, but not for "
                 "yours (build %s). Updating the game may help.",
                 db.builds, game->bid);
        result = db.builds ? Download_NoCheatsForBuild : Download_NoCheats;
        goto done;
    }
    if (!text) {
        snprintf(message, message_size, "The database entry for build %s is empty.", game->bid);
        result = Download_NoCheats;
        goto done;
    }

    if (!makeDirs(dir) || !writeFile(path, text, db.size)) {
        snprintf(message, message_size, "Cannot write %s", path);
        goto done;
    }
    if (!installModule(game->id, message, message_size))
        goto done;
    snprintf(message, message_size, "%u cheat(s) saved for build %s.", *count, game->bid);
    appLog("%016lX: %s", game->id, message);
    result = Download_Ok;
done:
    free(text);
    free(r.body);
    gameRefresh(game);
    return result;
}

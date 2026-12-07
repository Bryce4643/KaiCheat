// SPDX-License-Identifier: GPL-2.0-only
// Reading switch-cheats-db's per-title files (no network here, so the host
// tests can run it):
//   cheats/<TID>.json    {"<BID>": {"[name]": "[name]\n<codes>\n\n", ...}, ...}
//   versions/<TID>.json  {"<version>": "<BID>", ..., "latest": n, "title": "..."}
#include "app.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>

bool dbVersionBuildId(const char* json, size_t size, u32 version, char bid[17]) {
    Json j = {json, json + size};
    char key[32], want[16];
    snprintf(want, sizeof(want), "%u", version);
    if (!jsonEnterObject(&j))
        return false;
    int k;
    while ((k = jsonNextKey(&j, key, sizeof(key))) == 1) {
        if (strcmp(key, want) != 0) {
            if (!jsonSkipValue(&j))
                return false;
            continue;
        }
        char* value = NULL;
        size_t len = 0;
        if (!jsonReadString(&j, &value, &len))
            return false;
        const bool ok = isHex16(value, len);
        if (ok) {
            for (int i = 0; i < 16; i++)
                bid[i] = (char)toupper((unsigned char)value[i]);
            bid[16] = '\0';
        }
        free(value);
        return ok;
    }
    return false;
}

char* dbCheatsForBuild(const char* json, size_t size, const char* bid, DbCheats* out) {
    memset(out, 0, sizeof(*out));
    Json j = {json, json + size};
    if (!jsonEnterObject(&j)) {
        out->bad = true;
        return NULL;
    }
    char* text = NULL;
    size_t text_size = 0, text_cap = 0;
    char key[80];
    int k;
    while ((k = jsonNextKey(&j, key, sizeof(key))) == 1) {
        if (!isHex16(key, strlen(key))) {
            if (!jsonSkipValue(&j))
                break;
            continue;
        }
        out->builds++;
        if (out->found || strcasecmp(key, bid) != 0) {
            if (!jsonSkipValue(&j))
                break;
            continue;
        }
        out->found = true;
        if (!jsonEnterObject(&j))
            break;
        char name[256];
        while (jsonNextKey(&j, name, sizeof(name)) == 1) {
            char* codes = NULL;
            size_t len = 0;
            if (!jsonReadString(&j, &codes, &len)) {
                if (!jsonSkipValue(&j))
                    break;
                continue;
            }
            if (text_size + len + 4 > text_cap) {
                size_t cap = text_cap ? text_cap * 2 : 16384;
                while (cap < text_size + len + 4)
                    cap *= 2;
                char* p = realloc(text, cap);
                if (!p) {
                    free(codes);
                    break;
                }
                text = p;
                text_cap = cap;
            }
            memcpy(text + text_size, codes, len);
            text_size += len;
            // Each entry ends with a blank line.
            while (text_size < 2 || text[text_size - 1] != '\n' || text[text_size - 2] != '\n')
                text[text_size++] = '\n';
            text[text_size] = '\0';
            free(codes);
            out->cheats++;
        }
    }
    if (k < 0)
        out->bad = !out->found;
    out->size = text_size;
    if (!text_size) {
        free(text);
        return NULL;
    }
    return text;
}

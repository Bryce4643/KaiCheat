// SPDX-License-Identifier: GPL-2.0-only
// The build ID of an installed game: the first 8 bytes of its main NSO's
// build ID, as cheat files are named.
#include "app.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// FS's FileSystemProxyType Code (the ExeFS); libounce does not name it.
#define FS_TYPE_CODE ((FsFileSystemType)0)

static bool readMainBuildId(FsFileSystem* fs, char bid[17], char* error, size_t error_size) {
    FsFile file;
    Result rc = fsFsOpenFile(fs, "/main", FsOpenMode_Read, &file);
    if (R_FAILED(rc)) {
        snprintf(error, error_size, "open main: 0x%x", rc);
        return false;
    }
    u8 header[0x60];
    u64 read = 0;
    rc = fsFileRead(&file, 0, header, sizeof(header), FsReadOption_None, &read);
    fsFileClose(&file);
    if (R_FAILED(rc) || read < sizeof(header) || memcmp(header, "NSO0", 4) != 0) {
        snprintf(error, error_size, "read main: 0x%x", rc);
        return false;
    }
    for (int i = 0; i < 8; i++)
        snprintf(bid + i * 2, 3, "%02X", header[0x40 + i]);
    return true;
}

typedef struct {
    bool found;
    u8 meta_type;
    u8 storage;
    u32 version;
} Newest;

/// The newest program of a game: its update if one is installed.
static Newest newestContent(u64 id) {
    Newest best = {0};
    NsApplicationContentMetaStatus list[16];
    s32 count = 0;
    if (R_FAILED(nsListApplicationContentMetaStatus(id, 0, list, ARRAY_SIZE(list), &count)))
        return best;
    for (s32 i = 0; i < count; i++) {
        const u8 type = list[i].meta_type;
        if (type != NcmContentMetaType_Application && type != NcmContentMetaType_Patch)
            continue;
        if (!best.found || list[i].version > best.version ||
            (list[i].version == best.version && type == NcmContentMetaType_Patch)) {
            best.found = true;
            best.meta_type = type;
            best.storage = list[i].storageID;
            best.version = list[i].version;
        }
    }
    return best;
}

bool installedVersion(u64 id, u32* out) {
    const Newest n = newestContent(id);
    if (n.found)
        *out = n.version;
    return n.found;
}

static bool fromContentPath(u64 id, char bid[17], char* error, size_t error_size) {
    const Newest n = newestContent(id);
    if (!n.found) {
        snprintf(error, error_size, "no content found");
        return false;
    }
    const u64 meta_id = n.meta_type == NcmContentMetaType_Patch ? (id | 0x800) : id;
    NcmContentMetaDatabase db;
    Result rc = ncmOpenContentMetaDatabase(&db, (NcmStorageId)n.storage);
    if (R_FAILED(rc)) {
        snprintf(error, error_size, "meta db: 0x%x", rc);
        return false;
    }
    NcmContentMetaKey key;
    NcmContentId content;
    rc = ncmContentMetaDatabaseGetLatestContentMetaKey(&db, &key, meta_id);
    if (R_SUCCEEDED(rc))
        rc = ncmContentMetaDatabaseGetContentIdByType(&db, &content, &key, NcmContentType_Program);
    ncmContentMetaDatabaseClose(&db);
    if (R_FAILED(rc)) {
        snprintf(error, error_size, "program content: 0x%x", rc);
        return false;
    }
    NcmContentStorage storage;
    rc = ncmOpenContentStorage(&storage, (NcmStorageId)n.storage);
    if (R_FAILED(rc)) {
        snprintf(error, error_size, "storage: 0x%x", rc);
        return false;
    }
    char path[FS_MAX_PATH] = {0};
    rc = ncmContentStorageGetPath(&storage, path, sizeof(path), &content);
    ncmContentStorageClose(&storage);
    if (R_FAILED(rc)) {
        snprintf(error, error_size, "content path: 0x%x", rc);
        return false;
    }
    FsFileSystem fs;
    rc = fsOpenFileSystemWithId(&fs, id, FS_TYPE_CODE, path, FsContentAttributes_All);
    if (R_FAILED(rc)) {
        snprintf(error, error_size, "open code: 0x%x", rc);
        appLog("%016lX: cannot open code at %s: 0x%x", id, path, rc);
        return false;
    }
    const bool ok = readMainBuildId(&fs, bid, error, error_size);
    fsFsClose(&fs);
    return ok;
}

bool buildIdFromCode(u64 id, char bid[17], char* error, size_t error_size) {
    static bool ncm_ready;
    if (!ncm_ready)
        ncm_ready = R_SUCCEEDED(ncmInitialize());

    // The code as the game runs it, with its update.
    FsFileSystem fs;
    Result rc = fsOpenFileSystemWithPatch(&fs, id, FS_TYPE_CODE);
    if (R_SUCCEEDED(rc)) {
        const bool ok = readMainBuildId(&fs, bid, error, error_size);
        fsFsClose(&fs);
        if (ok) {
            appLog("%016lX: build %s (patched code)", id, bid);
            return true;
        }
    } else {
        appLog("%016lX: OpenFileSystemWithPatch: 0x%x", id, rc);
    }
    if (ncm_ready && fromContentPath(id, bid, error, error_size)) {
        appLog("%016lX: build %s (content)", id, bid);
        return true;
    }
    appLog("%016lX: no build ID from code: %s", id, error);
    return false;
}

bool buildIdFromRecord(u64 id, char bid[17]) {
    char path[FS_MAX_PATH];
    snprintf(path, sizeof(path), SEEN_DIR "/%016lX.txt", id);
    char* text = readFile(path, 4096, NULL);
    if (!text)
        return false;
    const char* b = strstr(text, "build_id=");
    bool ok = false;
    if (b && strlen(b + 9) >= 16 && isHex16(b + 9, 16)) {
        for (int i = 0; i < 16; i++)
            bid[i] = (char)toupper((unsigned char)b[9 + i]);
        bid[16] = '\0';
        ok = true;
    }
    free(text);
    return ok;
}

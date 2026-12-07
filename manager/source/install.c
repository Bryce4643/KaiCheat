// SPDX-License-Identifier: GPL-2.0-only
// Files on the SD card: the KaiCheat module and cheat files, where kaiHEN's
// LayeredFS and KaiCheat look for them.
#include "app.h"
#include "kaicheat_module_bin.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

// ------------------------------------------------------------ file helpers

bool fileExists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

bool dirExists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

bool makeDirs(const char* path) {
    char buf[FS_MAX_PATH];
    snprintf(buf, sizeof(buf), "%s", path);
    char* start = strstr(buf, ":/");
    start = start ? start + 2 : buf;
    for (char* p = start; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(buf, 0777);
            *p = '/';
        }
    }
    mkdir(buf, 0777);
    return dirExists(buf);
}

char* readFile(const char* path, size_t max, size_t* out_size) {
    FILE* f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 0 || (size_t)size > max) {
        fclose(f);
        return NULL;
    }
    char* data = malloc((size_t)size + 1);
    if (!data) {
        fclose(f);
        return NULL;
    }
    const size_t n = fread(data, 1, (size_t)size, f);
    fclose(f);
    data[n] = '\0';
    if (out_size)
        *out_size = n;
    return data;
}

bool writeFile(const char* path, const void* data, size_t size) {
    char tmp[FS_MAX_PATH];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE* f = fopen(tmp, "wb");
    if (!f) {
        appLog("cannot write %s (errno %d)", tmp, errno);
        return false;
    }
    const bool ok = fwrite(data, 1, size, f) == size;
    if (fclose(f) != 0 || !ok) {
        remove(tmp);
        appLog("writing %s failed", tmp);
        return false;
    }
    remove(path);
    if (rename(tmp, path) != 0) {
        appLog("cannot rename %s (errno %d)", tmp, errno);
        remove(tmp);
        return false;
    }
    return true;
}

bool copyFile(const char* from, const char* to, char* error, size_t error_size) {
    size_t size = 0;
    char* data = readFile(from, 32 * 1024 * 1024, &size);
    if (!data) {
        snprintf(error, error_size, "Cannot read %s", from);
        return false;
    }
    const bool ok = writeFile(to, data, size);
    free(data);
    if (!ok)
        snprintf(error, error_size, "Cannot write %s", to);
    return ok;
}

// ------------------------------------------------------------- the module

static void gameDir(char* out, size_t size, u64 id) {
    snprintf(out, size, CONTENTS_DIR "/%016lX", id);
}

/// The name of the KaiCheat module in a game's exefs folder, from the
/// marker the manager writes. Without a marker, a subsdk9 next to a cheats
/// folder is taken as KaiCheat (installed by hand).
static bool moduleName(u64 id, char* name, size_t size) {
    char dir[FS_MAX_PATH], path[FS_MAX_PATH];
    gameDir(dir, sizeof(dir), id);
    snprintf(path, sizeof(path), "%s/" MARKER_NAME, dir);
    char* marker = readFile(path, 4096, NULL);
    if (marker) {
        const char* m = strstr(marker, "module=");
        bool ok = false;
        if (m) {
            m += 7;
            size_t n = 0;
            while (m[n] && m[n] != '\n' && m[n] != '\r' && n + 1 < size) {
                name[n] = m[n];
                n++;
            }
            name[n] = '\0';
            ok = n > 0;
        }
        free(marker);
        if (ok)
            return true;
    }
    snprintf(path, sizeof(path), "%s/exefs/" MODULE_NAME, dir);
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size > 512 * 1024)
        return false;
    snprintf(path, sizeof(path), "%s/cheats", dir);
    char atmo[FS_MAX_PATH];
    snprintf(atmo, sizeof(atmo), ATMOSPHERE_DIR "/%016lX/cheats", id);
    if (!dirExists(path) && !dirExists(atmo))
        return false;
    snprintf(name, size, MODULE_NAME);
    return true;
}

bool moduleInstalled(u64 id) {
    char name[32], path[FS_MAX_PATH];
    if (!moduleName(id, name, sizeof(name)))
        return false;
    snprintf(path, sizeof(path), CONTENTS_DIR "/%016lX/exefs/%s", id, name);
    return fileExists(path);
}

bool moduleOutdated(u64 id) {
    char name[32], path[FS_MAX_PATH];
    if (!moduleName(id, name, sizeof(name)))
        return false;
    snprintf(path, sizeof(path), CONTENTS_DIR "/%016lX/exefs/%s", id, name);
    size_t size = 0;
    char* data = readFile(path, 1024 * 1024, &size);
    if (!data)
        return false;
    const bool same = size == kaicheat_module_bin_size &&
                      !memcmp(data, kaicheat_module_bin, size);
    free(data);
    return !same;
}

static bool installModuleAt(u64 id, char* error, size_t error_size) {
    char dir[FS_MAX_PATH], path[FS_MAX_PATH], name[32];
    gameDir(dir, sizeof(dir), id);
    snprintf(path, sizeof(path), "%s/exefs", dir);
    if (!makeDirs(path)) {
        snprintf(error, error_size, "Cannot create %s", path);
        return false;
    }
    // Keep the name KaiCheat already has; else subsdk9, or the first free
    // name if another mod uses subsdk9.
    if (!moduleName(id, name, sizeof(name))) {
        snprintf(name, sizeof(name), MODULE_NAME);
        for (int n = 9; n >= 0; n--) {
            snprintf(name, sizeof(name), "subsdk%d", n);
            snprintf(path, sizeof(path), "%s/exefs/%s", dir, name);
            if (!fileExists(path))
                break;
            if (n == 0) {
                snprintf(error, error_size, "Every subsdk name is taken in %s/exefs", dir);
                return false;
            }
        }
    }
    snprintf(path, sizeof(path), "%s/exefs/%s", dir, name);
    if (!writeFile(path, kaicheat_module_bin, kaicheat_module_bin_size)) {
        snprintf(error, error_size, "Cannot write %s", path);
        return false;
    }
    char marker[256];
    const int n = snprintf(marker, sizeof(marker),
                           "Installed by " APP_NAME ". Delete exefs/%s and this file to remove it.\n"
                           "module=%s\nversion=" KC_VERSION "\n",
                           name, name);
    snprintf(path, sizeof(path), "%s/" MARKER_NAME, dir);
    writeFile(path, marker, (size_t)n);
    appLog("installed KaiCheat in %s/exefs/%s", dir, name);
    return true;
}

bool installModule(u64 id, char* error, size_t error_size) {
    if (!installModuleAt(id, error, error_size))
        return false;
    // A Switch 2 Edition runs with the 04 ID. Its folder exists if kaiHEN or
    // KaiCheat has seen it run, or the user made it.
    const u64 id2 = switch2Id(id);
    char path[FS_MAX_PATH];
    snprintf(path, sizeof(path), SEEN_DIR "/%016lX.txt", id2);
    char dir[FS_MAX_PATH];
    gameDir(dir, sizeof(dir), id2);
    if (id2 != id && (dirExists(dir) || fileExists(path)))
        installModuleAt(id2, error, error_size);
    return true;
}

static bool removeModuleAt(u64 id) {
    char dir[FS_MAX_PATH], path[FS_MAX_PATH], name[32];
    gameDir(dir, sizeof(dir), id);
    if (!moduleName(id, name, sizeof(name)))
        return false;
    snprintf(path, sizeof(path), "%s/exefs/%s", dir, name);
    remove(path);
    snprintf(path, sizeof(path), "%s/" MARKER_NAME, dir);
    remove(path);
    snprintf(path, sizeof(path), "%s/exefs", dir);
    rmdir(path); // Only if empty.
    appLog("removed KaiCheat from %s", dir);
    return true;
}

bool removeModule(u64 id, char* error, size_t error_size) {
    const bool a = removeModuleAt(id);
    const bool b = switch2Id(id) != id && removeModuleAt(switch2Id(id));
    if (!a && !b) {
        snprintf(error, error_size, "KaiCheat is not installed for this game.");
        return false;
    }
    return true;
}

// ------------------------------------------------------------- cheat files

bool installCheatFile(const char* source, u64 id, const char* bid, char* error, size_t error_size) {
    char dir[FS_MAX_PATH], dest[FS_MAX_PATH];
    snprintf(dir, sizeof(dir), CONTENTS_DIR "/%016lX/cheats", id);
    if (!makeDirs(dir)) {
        snprintf(error, error_size, "Cannot create %s", dir);
        return false;
    }
    snprintf(dest, sizeof(dest), "%s/%s.txt", dir, bid);
    if (strcasecmp(source, dest) != 0 && !copyFile(source, dest, error, error_size))
        return false;
    appLog("installed %s as %s", source, dest);
    return installModule(id, error, error_size);
}

static bool isCheatFileName(const char* name) {
    const size_t n = strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".txt") && strcasecmp(name, "toggles.txt") != 0;
}

u32 listCheatFiles(u64 id, CheatFileEntry* out, u32 max) {
    static const char* const roots[] = {CONTENTS_DIR, ATMOSPHERE_DIR};
    const u64 ids[2] = {id, switch2Id(id)};
    u32 count = 0;
    for (u32 r = 0; r < ARRAY_SIZE(roots); r++) {
        for (u32 k = 0; k < 2; k++) {
            if (k == 1 && ids[1] == ids[0])
                continue;
            char dir[FS_MAX_PATH];
            snprintf(dir, sizeof(dir), "%s/%016lX/cheats", roots[r], ids[k]);
            DIR* d = opendir(dir);
            if (!d)
                continue;
            struct dirent* e;
            while ((e = readdir(d))) {
                if (!isCheatFileName(e->d_name))
                    continue;
                if (out && count < max) {
                    CheatFileEntry* c = &out[count];
                    snprintf(c->path, sizeof(c->path), "%s/%s", dir, e->d_name);
                    const size_t n = strlen(e->d_name) - 4;
                    c->bid[0] = '\0';
                    if (isHex16(e->d_name, n)) {
                        for (size_t i = 0; i < 16; i++)
                            c->bid[i] = (char)toupper((unsigned char)e->d_name[i]);
                        c->bid[16] = '\0';
                    }
                    c->atmosphere = r == 1;
                }
                count++;
            }
            closedir(d);
        }
    }
    return count;
}

u32 countCheatFiles(u64 id) {
    return listCheatFiles(id, NULL, 0);
}

void forEachSdTitle(void (*cb)(u64 id, void* ctx), void* ctx) {
    static const char* const roots[] = {CONTENTS_DIR, ATMOSPHERE_DIR};
    for (u32 r = 0; r < ARRAY_SIZE(roots); r++) {
        DIR* d = opendir(roots[r]);
        if (!d)
            continue;
        struct dirent* e;
        while ((e = readdir(d))) {
            if (!isHex16(e->d_name, strlen(e->d_name)))
                continue;
            const u64 id = parseHex64(e->d_name);
            char path[FS_MAX_PATH];
            snprintf(path, sizeof(path), "%s/%s/cheats", roots[r], e->d_name);
            bool has = false;
            DIR* c = opendir(path);
            if (c) {
                struct dirent* f;
                while (!has && (f = readdir(c)))
                    has = isCheatFileName(f->d_name);
                closedir(c);
            }
            if (has || (r == 0 && moduleInstalled(id)))
                cb(id, ctx);
        }
        closedir(d);
    }
}

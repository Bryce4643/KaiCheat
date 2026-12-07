// SPDX-License-Identifier: GPL-2.0-only
// Host tests of KaiCheat Manager's JSON reader, cheat database parsing and
// cheat file identification.
//
//   make manager-test HOSTCC=clang [DB=folder with switch-cheats-db files]
//
// With DB, it also reads real files from switch-cheats-db: sonic_cheats.json,
// sonic_versions.json (01009AA000FAA000) and botw_cheats.json (01007EF00011E000).
#define KC_VERSION "test"
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define makeDirsHost(p) _mkdir(p)
#else
#define makeDirsHost(p) mkdir(p, 0777)
#endif

static int g_failures;
#define CHECK(x)                                                         \
    do {                                                                 \
        if (!(x)) {                                                      \
            printf("%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #x); \
            g_failures++;                                                \
        }                                                                \
    } while (0)

void appLog(const char* fmt, ...) {
    (void)fmt;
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
    size_t n = fread(data, 1, (size_t)size, f);
    fclose(f);
    data[n] = '\0';
    if (out_size)
        *out_size = n;
    return data;
}

static const char* g_tmp;

static void writeText(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
}

static void testJson(void) {
    const char* doc = "{ \"a\" : \"x\\\"y\\n\\u00e9\\ud83d\\ude00\", \"skip\": {\"n\": [1, 2, {\"q\": null}]},"
                      " \"num\": -42, \"t\": true }";
    Json j = {doc, doc + strlen(doc)};
    char key[16];
    CHECK(jsonEnterObject(&j));
    CHECK(jsonNextKey(&j, key, sizeof(key)) == 1 && !strcmp(key, "a"));
    char* s = NULL;
    size_t len = 0;
    CHECK(jsonReadString(&j, &s, &len));
    CHECK(s && !strcmp(s, "x\"y\n\xC3\xA9\xF0\x9F\x98\x80") && len == 10);
    free(s);
    CHECK(jsonNextKey(&j, key, sizeof(key)) == 1 && !strcmp(key, "skip"));
    CHECK(jsonSkipValue(&j));
    CHECK(jsonNextKey(&j, key, sizeof(key)) == 1 && !strcmp(key, "num"));
    s64 n = 0;
    CHECK(jsonReadInt(&j, &n) && n == -42);
    CHECK(jsonNextKey(&j, key, sizeof(key)) == 1 && !strcmp(key, "t"));
    CHECK(jsonSkipValue(&j));
    CHECK(jsonNextKey(&j, key, sizeof(key)) == 0);
    // A key too long for the buffer is skipped, not overflowed.
    const char* longkey = "{\"0123456789abcdefghij\": 1}";
    Json k = {longkey, longkey + strlen(longkey)};
    CHECK(jsonEnterObject(&k));
    CHECK(jsonNextKey(&k, key, 8) == 1 && key[0] == '\0');
    CHECK(jsonSkipValue(&k));
    CHECK(jsonNextKey(&k, key, 8) == 0);
    // Broken input fails instead of running past the end.
    const char* bad = "{\"a\": \"unterminated";
    Json b = {bad, bad + strlen(bad)};
    CHECK(jsonEnterObject(&b));
    CHECK(jsonNextKey(&b, key, sizeof(key)) == 1);
    CHECK(!jsonReadString(&b, &s, &len));
}

static void testDatabase(void) {
    const char* doc =
        "{\n"
        "  \"1111111111111111\": {\"[Other]\": \"[Other]\\n04000000 00000000 00000001\\n\\n\"},\n"
        "  \"03fd1524e17a841c\": {\n"
        "    \"[A]\": \"[A]\\n04010000 006c7644 0098967F\\n\\n\",\n"
        "    \"[B \\\"quoted\\\"]\": \"[B \\\"quoted\\\"]\\n01010000 0185314d 00000000\"\n"
        "  },\n"
        "  \"attribution\": {\"x\": \"y\"}\n"
        "}\n";
    DbCheats db;
    char* text = dbCheatsForBuild(doc, strlen(doc), "03FD1524E17A841C", &db);
    CHECK(db.found && db.builds == 2 && db.cheats == 2 && !db.bad);
    CHECK(text && !strcmp(text, "[A]\n04010000 006c7644 0098967F\n\n"
                                "[B \"quoted\"]\n01010000 0185314d 00000000\n\n"));
    CHECK(text && db.size == strlen(text));
    free(text);
    text = dbCheatsForBuild(doc, strlen(doc), "2222222222222222", &db);
    CHECK(!text && !db.found && db.builds == 2);
    CHECK(!dbCheatsForBuild("not json", 8, "2222222222222222", &db) && db.bad);

    const char* versions = "{ \"0\": \"E3D99D48B8F09DF8\", \"131072\": \"03fd1524e17a841c\", "
                           "\"latest\": 131072, \"title\": \"Sonic Mania\" }";
    char bid[17] = "";
    CHECK(dbVersionBuildId(versions, strlen(versions), 131072, bid) && !strcmp(bid, "03FD1524E17A841C"));
    CHECK(dbVersionBuildId(versions, strlen(versions), 0, bid) && !strcmp(bid, "E3D99D48B8F09DF8"));
    CHECK(!dbVersionBuildId(versions, strlen(versions), 65536, bid));
}

static void testRealDatabase(const char* dir) {
    char path[512];
    size_t size = 0;
    snprintf(path, sizeof(path), "%s/sonic_cheats.json", dir);
    char* json = readFile(path, 64 << 20, &size);
    if (!json) {
        printf("(no %s; real database files skipped)\n", path);
        return;
    }
    DbCheats db;
    char* text = dbCheatsForBuild(json, size, "03FD1524E17A841C", &db);
    CHECK(text && db.found && db.cheats > 3);
    // The result reads back as a cheat file with the same entries.
    snprintf(path, sizeof(path), "%s/sonic_out.txt", g_tmp);
    writeText(path, text ? text : "");
    char names[64][64];
    CHECK(text && cheatFileNames(path, names, 64) == db.cheats);
    CHECK(text && !strcmp(names[0], "9999999 Score"));
    free(text);
    free(json);

    snprintf(path, sizeof(path), "%s/sonic_versions.json", dir);
    json = readFile(path, 1 << 20, &size);
    char bid[17] = "";
    CHECK(json && dbVersionBuildId(json, size, 131072, bid) && !strcmp(bid, "03FD1524E17A841C"));
    free(json);

    snprintf(path, sizeof(path), "%s/botw_cheats.json", dir);
    json = readFile(path, 64 << 20, &size);
    if (json) {
        text = dbCheatsForBuild(json, size, "8E9978D50BDD20B4", &db);
        CHECK(text && db.found && db.builds >= 2 && db.cheats > 5);
        printf("botw: %u builds, %u cheats for 8E9978D50BDD20B4, %zu bytes\n", db.builds, db.cheats,
               db.size);
        free(text);
        free(json);
    }
}

static void testIdentify(void) {
    char path[512], error[160];
    CheatFileInfo info;

    // A header line names both.
    snprintf(path, sizeof(path), "%s/whatever.txt", g_tmp);
    writeText(path, "[Sonic Mania 1.04 TID: 01009AA000FAA000 BID: 03FD1524E17A841C]\n\n"
                    "[Low Time]\n01010000 0185314d 00000000\n\n{Master}\n04000000 00000000 00000001\n");
    CHECK(cheatFileIdentify(path, &info, error, sizeof(error)));
    CHECK(info.tid == 0x01009AA000FAA000ull && !strcmp(info.bid, "03FD1524E17A841C"));
    CHECK(info.cheats == 2);

    // The name is the build ID; no title ID anywhere.
    snprintf(path, sizeof(path), "%s/8c93b930348c9787.txt", g_tmp);
    writeText(path, "[60 FPS]\n580F0000 0410C058\n780F0000 00000F14\n640F0000 00000000 00000001\n");
    CHECK(cheatFileIdentify(path, &info, error, sizeof(error)));
    CHECK(info.tid == 0 && !strcmp(info.bid, "8C93B930348C9787") && info.cheats == 1);
    CHECK(!strcmp(info.title, "60 FPS"));

    // Atmosphère's layout gives the title ID.
    char dir[512];
    snprintf(dir, sizeof(dir), "%s/0100ABCD12340000", g_tmp);
    makeDirsHost(dir);
    snprintf(dir, sizeof(dir), "%s/0100ABCD12340000/cheats", g_tmp);
    makeDirsHost(dir);
    snprintf(path, sizeof(path), "%s/0123456789ABCDEF.txt", dir);
    writeText(path, "[X]\n04000000 00000000 00000001\n");
    CHECK(cheatFileIdentify(path, &info, error, sizeof(error)));
    CHECK(info.tid == 0x0100ABCD12340000ull && !strcmp(info.bid, "0123456789ABCDEF"));

    // Not a cheat file.
    snprintf(path, sizeof(path), "%s/readme.txt", g_tmp);
    writeText(path, "This is a readme.\nIt has words.\nAnd 12345678 a number.\n");
    CHECK(!cheatFileIdentify(path, &info, error, sizeof(error)));
}

int main(int argc, char** argv) {
    g_tmp = argc > 1 ? argv[1] : ".";
    testJson();
    testDatabase();
    testIdentify();
    if (argc > 2)
        testRealDatabase(argv[2]);
    if (g_failures) {
        printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    printf("all manager tests passed\n");
    return 0;
}

// SPDX-License-Identifier: GPL-2.0-only
// KaiCheat Manager: puts KaiCheat and cheat files where kaiHEN and KaiCheat
// look for them.
#pragma once
#include <switch.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define APP_NAME "KaiCheat Manager"
#define APP_DIR "sdmc:/switch/kaicheat-manager"
#define CONTENTS_DIR "sdmc:/kaihen/contents"
#define ATMOSPHERE_DIR "sdmc:/atmosphere/contents"
#define SEEN_DIR "sdmc:/kaihen/kaicheat/games"
#define MODULE_NAME "subsdk9"
#define MARKER_NAME "kaicheat.txt"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

// ------------------------------------------------------------------ log.c

void logOpen(void);
void logClose(void);
void appLog(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// ----------------------------------------------------------------- games.c

typedef enum {
    BidSource_None,
    BidSource_Code, ///< Read from the installed game's code.
    BidSource_Seen, ///< Recorded by KaiCheat when the game ran.
    BidSource_Database, ///< The cheat database's version list, from the version number.
} BidSource;

typedef struct {
    u64 id;            ///< Title ID (01...).
    char name[96];
    char version[24];  ///< Display version, from the game's control data.
    u32 version_number; ///< Installed version (with its update), 0 if unknown.
    bool installed;    ///< Listed by the system (else: only a folder on the SD card).
    // From the SD card (gameRefresh).
    bool module;       ///< KaiCheat is in kaihen/contents/<id>/exefs.
    bool module_04;    ///< ... and in the Switch 2 Edition folder (04...).
    u32 cheat_files;   ///< .txt files in both cheat folders.
    // The installed version's build ID (gameDetectBuildId).
    bool bid_tried;
    BidSource bid_source;
    char bid[17];      ///< First 8 bytes in hex, as cheat files are named.
    char bid_error[48];
    // The game's icon: the JPEG from its control data, decoded when shown
    // (icons.c).
    u8* icon_jpeg;
    u32 icon_jpeg_size;
    u32* icon;         ///< ICON_SIZE x ICON_SIZE pixels, or NULL.
    u32 icon_used;     ///< When it was last shown, for the cache.
    bool icon_failed;
} Game;

typedef struct {
    Game* items;
    u32 count;
    u32 capacity;
    bool system_list; ///< The system's list of games could be read.
} GameList;

void gamesLoad(GameList* list);

// ----------------------------------------------------------------- icons.c
#define ICON_SIZE 256
/// Call once a frame: allows one icon to be decoded in it.
void iconsFrame(void);
/// The game's icon, or NULL (none, or not decoded yet).
const u32* gameIcon(GameList* list, Game* game);
void iconsFree(Game* game);
/// KaiCheat's logo (square, with transparency), small (header) or big.
const u32* logoImage(bool big, int* size);
void gamesFree(GameList* list);
Game* gamesFind(GameList* list, u64 id);
/// Adds a game that only the SD card knows of.
Game* gamesAdd(GameList* list, u64 id);
void gamesSort(GameList* list);
void gameRefresh(Game* game);
/// Reads the build ID of the installed version, once.
void gameDetectBuildId(Game* game);

/// The Switch 2 Edition ID of a title ID: 04 in place of 01.
static inline u64 switch2Id(u64 id) {
    return (id & 0x00FFFFFFFFFFFFFFull) | 0x0400000000000000ull;
}

// -------------------------------------------------------------- buildid.c

/// Reads the build ID of an installed game's main code. On failure,
/// *error says why.
bool buildIdFromCode(u64 id, char bid[17], char* error, size_t error_size);
/// Reads the record KaiCheat writes when the game runs.
bool buildIdFromRecord(u64 id, char bid[17]);
/// The installed version number: the update's if there is one.
bool installedVersion(u64 id, u32* out);

// ------------------------------------------------------------ cheatfile.c

typedef struct {
    u64 tid;         ///< 0 if unknown.
    char bid[17];    ///< "" if unknown.
    u32 cheats;      ///< Entries with codes.
    char title[64];  ///< The first entry's name, which is often the game's.
} CheatFileInfo;

/// Reads a cheat file and works out its game and build from its path and
/// header line. Returns false if it does not look like a cheat file.
bool cheatFileIdentify(const char* path, CheatFileInfo* info, char* error, size_t error_size);
/// Lists the names of a cheat file's entries.
u32 cheatFileNames(const char* path, char (*names)[64], u32 max);
bool isHex16(const char* s, size_t n);
u64 parseHex64(const char* s);

// -------------------------------------------------------------- install.c

/// Copies the KaiCheat module into a game's folder (and its 04 folder, when
/// that exists).
bool installModule(u64 id, char* error, size_t error_size);
bool removeModule(u64 id, char* error, size_t error_size);
/// Copies a cheat file to kaihen/contents/<id>/cheats/<bid>.txt, and
/// installs the module.
bool installCheatFile(const char* source, u64 id, const char* bid, char* error, size_t error_size);
bool moduleInstalled(u64 id);
/// The KaiCheat module in a game's folder is older than this app's.
bool moduleOutdated(u64 id);
/// Counts .txt cheat files (not toggles.txt) for a game in both roots.
u32 countCheatFiles(u64 id);

typedef struct {
    char path[FS_MAX_PATH];
    char bid[17];
    bool atmosphere; ///< In atmosphere/contents (read by KaiCheat, not managed here).
} CheatFileEntry;

u32 listCheatFiles(u64 id, CheatFileEntry* out, u32 max);

/// Calls cb for every title folder on the SD card that holds cheats or
/// KaiCheat, in either root. IDs are as named (04 folders stay 04).
void forEachSdTitle(void (*cb)(u64 id, void* ctx), void* ctx);

bool makeDirs(const char* path);
bool fileExists(const char* path);
bool dirExists(const char* path);
/// Reads a whole file, NUL-terminated. free() the result.
char* readFile(const char* path, size_t max, size_t* out_size);
bool writeFile(const char* path, const void* data, size_t size);
bool copyFile(const char* from, const char* to, char* error, size_t error_size);

// ------------------------------------------------------------------ net.c

typedef struct {
    char* body;   ///< NUL-terminated; free() it.
    size_t size;
    int status;   ///< HTTP status.
} HttpResponse;

bool netInit(char* error, size_t error_size);
void netExit(void);
/// GETs an https:// URL, following redirects.
bool httpsGet(const char* url, HttpResponse* out, char* error, size_t error_size);
/// Skip the server certificate check (only when the user chose to).
extern bool g_netInsecure;
/// The last failure was the TLS handshake (most likely the certificate).
extern bool g_netHandshakeFailed;

// ----------------------------------------------------------------- json.c

typedef struct {
    const char* p;
    const char* end;
} Json;

bool jsonEnterObject(Json* j);
/// 1: a key was read (the value is next); 0: end of the object; -1: error.
int jsonNextKey(Json* j, char* key, size_t key_size);
/// Reads a string value; free() *out.
bool jsonReadString(Json* j, char** out, size_t* out_len);
bool jsonReadInt(Json* j, s64* out);
bool jsonSkipValue(Json* j);

// -------------------------------------------------------------- dbparse.c

typedef struct {
    u32 builds;   ///< Builds the file has cheats for.
    bool found;   ///< ... ours among them.
    u32 cheats;   ///< Entries written.
    size_t size;  ///< Bytes of text.
    bool bad;     ///< The file could not be read as JSON.
} DbCheats;

/// The build ID of a version number in versions/<TID>.json.
bool dbVersionBuildId(const char* json, size_t size, u32 version, char bid[17]);
/// One build's cheats from cheats/<TID>.json, as a cheat file (free() it),
/// or NULL if it has none.
char* dbCheatsForBuild(const char* json, size_t size, const char* bid, DbCheats* out);

// ------------------------------------------------------------- download.c

#define DB_BASE "https://raw.githubusercontent.com/HamletDuFromage/switch-cheats-db/master"

typedef enum {
    Download_Ok,
    Download_NoCheats,        ///< The database has nothing for this game.
    Download_NoCheatsForBuild, ///< ... only for other versions.
    Download_NoBuildId,       ///< The installed version's build ID is unknown.
    Download_Exists,          ///< A cheat file for the build is there (and overwrite is off).
    Download_Error,
} DownloadResult;

/// Finds the game's build ID if needed (also from the database's version
/// list), downloads its cheats and installs them with KaiCheat. *count is
/// the number of cheats written.
DownloadResult downloadCheats(Game* game, bool overwrite, u32* count, char* message,
                              size_t message_size);

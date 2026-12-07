// SPDX-License-Identifier: GPL-2.0-only
// A minimal fsp-srv client on the FS root that HEN clones for homebrew.
// libounce's own FS functions keep per-thread state through the thread
// pointer, which a game's threads do not have, so the few commands KaiCheat
// needs are sent here directly. The root and the objects it opens are plain
// (non-domain) sessions.
#include "kc.h"
#include <kaihen.h>

enum {
    FsProxy_OpenSdCardFileSystem = 18,

    FsFs_CreateFile = 0,
    FsFs_DeleteFile = 1,
    FsFs_CreateDirectory = 2,
    FsFs_OpenFile = 8,
    FsFs_OpenDirectory = 9,

    FsFile_Read = 0,
    FsFile_Write = 1,
    FsFile_Flush = 2,
    FsFile_GetSize = 4,

    FsDir_Read = 0,
};

static Service g_sd;
static bool g_ready;

Result kcFsInit(void) {
    if (g_ready)
        return 0;
    Service hen;
    Result rc = kcRoOpenHen(&hen);
    if (R_FAILED(rc)) {
        kcLog("cannot open a HEN session: 0x%x", rc);
        return rc;
    }
    Handle root_handle = INVALID_HANDLE;
    rc = henGetFilesystemRoot(&hen, &root_handle);
    serviceClose(&hen);
    if (R_FAILED(rc)) {
        kcLog("HEN gave no FS root: 0x%x", rc);
        return rc;
    }
    Service root;
    serviceCreate(&root, root_handle);
    rc = serviceDispatch(&root, FsProxy_OpenSdCardFileSystem,
                         .out_num_objects = 1, .out_objects = &g_sd);
    serviceClose(&root);
    if (R_FAILED(rc)) {
        kcLog("cannot open the SD card: 0x%x", rc);
        return rc;
    }
    g_ready = true;
    return 0;
}

bool kcFsReady(void) {
    return g_ready;
}

typedef struct {
    char str[FS_MAX_PATH];
} FsPath;

static void makePath(FsPath* p, const char* path) {
    memset(p, 0, sizeof(*p));
    kcStrlcpy(p->str, path, sizeof(p->str));
}

#define PATH_BUFFER(p) \
    .buffer_attrs = {SfBufferAttr_HipcPointer | SfBufferAttr_In | SfBufferAttr_FixedSize}, \
    .buffers = {{(p).str, sizeof((p).str)}}

static Result openFile(const char* path, u32 mode, Service* out) {
    if (!g_ready)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    FsPath p;
    makePath(&p, path);
    return serviceDispatchIn(&g_sd, FsFs_OpenFile, mode, PATH_BUFFER(p),
                             .out_num_objects = 1, .out_objects = out);
}

static Result pathCommand(u32 cmd, const char* path) {
    if (!g_ready)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    FsPath p;
    makePath(&p, path);
    return serviceDispatch(&g_sd, cmd, PATH_BUFFER(p));
}

Result kcFsCreateFile(const char* path) {
    if (!g_ready)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    FsPath p;
    makePath(&p, path);
    const struct {
        u32 option;
        u32 pad;
        s64 size;
    } in = {0, 0, 0};
    return serviceDispatchIn(&g_sd, FsFs_CreateFile, in, PATH_BUFFER(p));
}

Result kcFsDeleteFile(const char* path) {
    return pathCommand(FsFs_DeleteFile, path);
}

Result kcFsCreateDirectory(const char* path) {
    return pathCommand(FsFs_CreateDirectory, path);
}

static Result fileGetSize(Service* f, s64* out) {
    return serviceDispatchOut(f, FsFile_GetSize, *out);
}

static Result fileRead(Service* f, s64 offset, void* buf, u64 size, u64* out_read) {
    const struct {
        u32 option;
        u32 pad;
        s64 offset;
        u64 size;
    } in = {0, 0, offset, size};
    return serviceDispatchInOut(f, FsFile_Read, in, *out_read,
        .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out |
                         SfBufferAttr_HipcMapTransferAllowsNonSecure},
        .buffers = {{buf, size}});
}

static Result fileWrite(Service* f, s64 offset, const void* buf, u64 size) {
    const struct {
        u32 option;
        u32 pad;
        s64 offset;
        u64 size;
    } in = {1 /* flush */, 0, offset, size};
    return serviceDispatchIn(f, FsFile_Write, in,
        .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In |
                         SfBufferAttr_HipcMapTransferAllowsNonSecure},
        .buffers = {{buf, size}});
}

Result kcFsReadFile(const char* path, void* buf, size_t cap, size_t* out_size) {
    *out_size = 0;
    Service f;
    Result rc = openFile(path, FsOpenMode_Read, &f);
    if (R_FAILED(rc))
        return rc;
    s64 size = 0;
    rc = fileGetSize(&f, &size);
    if (R_SUCCEEDED(rc) && (size < 0 || (u64)size > cap))
        rc = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    size_t done = 0;
    while (R_SUCCEEDED(rc) && done < (size_t)size) {
        u64 got = 0;
        rc = fileRead(&f, done, (u8*)buf + done, (size_t)size - done, &got);
        if (R_SUCCEEDED(rc) && !got)
            break;
        done += got;
    }
    serviceClose(&f);
    if (R_SUCCEEDED(rc))
        *out_size = done;
    return rc;
}

Result kcFsWriteAt(const char* path, s64 offset, const void* data, size_t size) {
    Service f;
    Result rc = openFile(path, FsOpenMode_Write | FsOpenMode_Append, &f);
    if (R_FAILED(rc))
        return rc;
    rc = fileWrite(&f, offset, data, size);
    serviceDispatch(&f, FsFile_Flush);
    serviceClose(&f);
    return rc;
}

Result kcFsWriteFile(const char* path, const void* data, size_t size) {
    kcFsDeleteFile(path);
    Result rc = kcFsCreateFile(path);
    if (R_FAILED(rc))
        return rc;
    return size ? kcFsWriteAt(path, 0, data, size) : 0;
}

Result kcFsListFiles(const char* path, KcDirCallback cb, void* ctx) {
    if (!g_ready)
        return MAKERESULT(Module_Libnx, LibnxError_NotInitialized);
    FsPath p;
    makePath(&p, path);
    Service d;
    const u32 mode = FsDirOpenMode_ReadFiles;
    Result rc = serviceDispatchIn(&g_sd, FsFs_OpenDirectory, mode,
                                  PATH_BUFFER(p), .out_num_objects = 1, .out_objects = &d);
    if (R_FAILED(rc))
        return rc;
    static FsDirectoryEntry entries[8];
    for (;;) {
        s64 count = 0;
        rc = serviceDispatchOut(&d, FsDir_Read, count,
            .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
            .buffers = {{entries, sizeof(entries)}});
        if (R_FAILED(rc) || count <= 0)
            break;
        for (s64 i = 0; i < count && i < (s64)KC_ARRAY_SIZE(entries); i++) {
            entries[i].name[sizeof(entries[i].name) - 1] = '\0';
            if (entries[i].type == FsDirEntryType_File)
                cb(entries[i].name, entries[i].file_size, ctx);
        }
    }
    serviceClose(&d);
    return rc;
}

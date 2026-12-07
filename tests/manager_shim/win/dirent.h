// Host stand-in for <dirent.h> on Windows, for tests/manager_preview.c: an
// empty directory listing.
#pragma once
#include <stddef.h>
typedef struct {
    int unused;
} DIR;
struct dirent {
    char d_name[256];
};
static inline DIR* opendir(const char* path) {
    (void)path;
    return NULL;
}
static inline struct dirent* readdir(DIR* d) {
    (void)d;
    return NULL;
}
static inline int closedir(DIR* d) {
    (void)d;
    return 0;
}

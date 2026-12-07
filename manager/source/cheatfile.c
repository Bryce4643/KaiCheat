// SPDX-License-Identifier: GPL-2.0-only
// Atmosphère cheat files: which game and build a file is for, and its
// entries.
#include "app.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

bool isHex16(const char* s, size_t n) {
    if (n != 16)
        return false;
    for (size_t i = 0; i < 16; i++)
        if (!isxdigit((unsigned char)s[i]))
            return false;
    return true;
}

u64 parseHex64(const char* s) {
    u64 v = 0;
    for (int i = 0; i < 16 && isxdigit((unsigned char)s[i]); i++) {
        const char c = s[i];
        v = v << 4 | (u64)(c <= '9' ? c - '0' : (tolower((unsigned char)c) - 'a' + 10));
    }
    return v;
}

static bool looksLikeTitleId(u64 id) {
    // 01... (Switch 1) or 04... (Switch 2), with a base ID's last digits.
    const u8 top = (u8)(id >> 56);
    return top == 0x01 || top == 0x04;
}

/// Finds "KEY: 0123456789ABCDEF" (any case, ':' or '=' optional) in s.
static bool findTagged(const char* s, size_t n, const char* key, char out[17]) {
    const size_t k = strlen(key);
    for (size_t i = 0; i + k < n; i++) {
        if (strncasecmp(s + i, key, k) != 0)
            continue;
        size_t j = i + k;
        while (j < n && (s[j] == ':' || s[j] == '=' || s[j] == ' '))
            j++;
        if (j + 16 <= n && isHex16(s + j, 16)) {
            for (int c = 0; c < 16; c++)
                out[c] = (char)toupper((unsigned char)s[j + c]);
            out[16] = '\0';
            return true;
        }
    }
    return false;
}

typedef struct {
    u32 entries;     ///< Entries with codes.
    u32 code_lines;
    u32 other_lines; ///< Lines that are neither names nor codes.
    char first[64];
} Scan;

static bool isCodeLine(const char* s, size_t n) {
    // One or more groups of 8 hex digits.
    size_t i = 0, groups = 0;
    while (i < n) {
        while (i < n && (s[i] == ' ' || s[i] == '\t'))
            i++;
        if (i >= n)
            break;
        size_t start = i;
        while (i < n && isxdigit((unsigned char)s[i]))
            i++;
        if (i - start != 8)
            return false;
        groups++;
    }
    return groups > 0;
}

static void scan(const char* text, size_t size, Scan* out, char (*names)[64], u32 max, u32* count) {
    memset(out, 0, sizeof(*out));
    bool in_entry = false, entry_has_code = false;
    u32 named = 0;
    size_t i = 0;
    while (i < size) {
        size_t start = i;
        while (i < size && text[i] != '\n')
            i++;
        size_t end = i++;
        while (start < end && isspace((unsigned char)text[start]))
            start++;
        while (end > start && isspace((unsigned char)text[end - 1]))
            end--;
        if (start == end)
            continue;
        const char c = text[start];
        if ((c == '[' && text[end - 1] == ']') || (c == '{' && text[end - 1] == '}')) {
            if (in_entry && entry_has_code)
                out->entries++;
            in_entry = true;
            entry_has_code = false;
            size_t len = end - start - 2;
            if (len >= 64)
                len = 63;
            if (!out->first[0]) {
                memcpy(out->first, text + start + 1, len);
                out->first[len] = '\0';
            }
            if (names && named < max) {
                memcpy(names[named], text + start + 1, len);
                names[named][len] = '\0';
                named++;
            }
        } else if (isCodeLine(text + start, end - start)) {
            out->code_lines++;
            entry_has_code = true;
        } else {
            out->other_lines++;
        }
    }
    if (in_entry && entry_has_code)
        out->entries++;
    if (count)
        *count = named;
}

bool cheatFileIdentify(const char* path, CheatFileInfo* info, char* error, size_t error_size) {
    memset(info, 0, sizeof(*info));
    size_t size = 0;
    char* text = readFile(path, 8 * 1024 * 1024, &size);
    if (!text) {
        snprintf(error, error_size, "Cannot read the file (or it is over 8 MB).");
        return false;
    }
    Scan s;
    scan(text, size, &s, NULL, 0, NULL);
    if (!s.code_lines || s.other_lines > s.code_lines) {
        free(text);
        snprintf(error, error_size, "This does not look like a cheat file.");
        return false;
    }
    info->cheats = s.entries;
    snprintf(info->title, sizeof(info->title), "%s", s.first);

    // The header line, as in "[Sonic Mania 1.04 TID: 01009AA000FAA000 BID: 03FD1524E17A841C]".
    char hex[17];
    const size_t head = size < 4096 ? size : 4096;
    if (findTagged(text, head, "TID", hex) && looksLikeTitleId(parseHex64(hex)))
        info->tid = parseHex64(hex);
    if (findTagged(text, head, "BID", hex))
        memcpy(info->bid, hex, 17);
    free(text);

    // The path: .../<TID>/cheats/<BID>.txt, as in Atmosphère.
    char copy[FS_MAX_PATH];
    snprintf(copy, sizeof(copy), "%s", path);
    char* name = strrchr(copy, '/');
    name = name ? name + 1 : copy;
    const char* dot = strrchr(name, '.');
    const size_t stem = dot ? (size_t)(dot - name) : strlen(name);
    if (isHex16(name, stem)) {
        const u64 v = parseHex64(name);
        // A file named by title ID rather than build ID.
        if (looksLikeTitleId(v) && (v & 0xFFF) == 0 && info->bid[0]) {
            if (!info->tid)
                info->tid = v;
        } else {
            for (int c = 0; c < 16; c++)
                info->bid[c] = (char)toupper((unsigned char)name[c]);
            info->bid[16] = '\0';
        }
    }
    if (!info->tid) {
        // The nearest folder named like a title ID.
        if (name > copy)
            name[-1] = '\0';
        char* p;
        while ((p = strrchr(copy, '/'))) {
            const char* part = p + 1;
            if (isHex16(part, strlen(part)) && looksLikeTitleId(parseHex64(part))) {
                info->tid = parseHex64(part);
                break;
            }
            *p = '\0';
        }
    }
    return true;
}

u32 cheatFileNames(const char* path, char (*names)[64], u32 max) {
    size_t size = 0;
    char* text = readFile(path, 8 * 1024 * 1024, &size);
    if (!text)
        return 0;
    Scan s;
    u32 count = 0;
    scan(text, size, &s, names, max, &count);
    free(text);
    return count;
}

// SPDX-License-Identifier: GPL-2.0-only
// Just enough JSON to read the cheat database: objects, strings, integers.
#include "app.h"
#include <stdlib.h>
#include <string.h>

static void skipSpace(Json* j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r'))
        j->p++;
}

static bool expect(Json* j, char c) {
    skipSpace(j);
    if (j->p < j->end && *j->p == c) {
        j->p++;
        return true;
    }
    return false;
}

bool jsonEnterObject(Json* j) {
    return expect(j, '{');
}

static int hexValue(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static bool readHex4(Json* j, u32* out) {
    if (j->end - j->p < 4)
        return false;
    u32 v = 0;
    for (int i = 0; i < 4; i++) {
        const int h = hexValue(j->p[i]);
        if (h < 0)
            return false;
        v = v << 4 | (u32)h;
    }
    j->p += 4;
    *out = v;
    return true;
}

static size_t putUtf8(char* out, u32 cp) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | cp >> 12);
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | cp >> 18);
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/// Decodes a string into out (which can hold at least the encoded length
/// plus one), or only skips it when out is NULL.
static bool readString(Json* j, char* out, size_t* out_len) {
    if (!expect(j, '"'))
        return false;
    size_t n = 0;
    while (j->p < j->end) {
        char c = *j->p++;
        if (c == '"') {
            if (out)
                out[n] = '\0';
            if (out_len)
                *out_len = n;
            return true;
        }
        if (c != '\\') {
            if (out)
                out[n] = c;
            n++;
            continue;
        }
        if (j->p >= j->end)
            return false;
        c = *j->p++;
        char e;
        switch (c) {
            case 'n': e = '\n'; break;
            case 't': e = '\t'; break;
            case 'r': e = '\r'; break;
            case 'b': e = '\b'; break;
            case 'f': e = '\f'; break;
            case '"': case '\\': case '/': e = c; break;
            case 'u': {
                u32 cp;
                if (!readHex4(j, &cp))
                    return false;
                if (cp >= 0xD800 && cp < 0xDC00 && j->end - j->p >= 6 && j->p[0] == '\\' &&
                    j->p[1] == 'u') {
                    j->p += 2;
                    u32 low;
                    if (!readHex4(j, &low))
                        return false;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                }
                char tmp[4];
                const size_t k = putUtf8(tmp, cp);
                if (out)
                    memcpy(out + n, tmp, k);
                n += k;
                continue;
            }
            default: return false;
        }
        if (out)
            out[n] = e;
        n++;
    }
    return false;
}

int jsonNextKey(Json* j, char* key, size_t key_size) {
    skipSpace(j);
    if (j->p < j->end && *j->p == '}') {
        j->p++;
        return 0;
    }
    if (j->p < j->end && *j->p == ',')
        j->p++;
    // Measure, then copy what fits.
    Json probe = *j;
    size_t len = 0;
    if (!readString(&probe, NULL, &len))
        return -1;
    if (len < key_size) {
        if (!readString(j, key, NULL))
            return -1;
    } else {
        *j = probe;
        if (key_size)
            key[0] = '\0';
    }
    return expect(j, ':') ? 1 : -1;
}

bool jsonReadString(Json* j, char** out, size_t* out_len) {
    skipSpace(j);
    // The decoded string is never longer than the encoded one.
    const char* start = j->p;
    Json probe = *j;
    if (!readString(&probe, NULL, NULL))
        return false;
    char* s = malloc((size_t)(probe.p - start) + 1);
    if (!s)
        return false;
    if (!readString(j, s, out_len)) {
        free(s);
        return false;
    }
    *out = s;
    return true;
}

bool jsonReadInt(Json* j, s64* out) {
    skipSpace(j);
    bool neg = false;
    if (j->p < j->end && *j->p == '-') {
        neg = true;
        j->p++;
    }
    if (j->p >= j->end || *j->p < '0' || *j->p > '9')
        return false;
    s64 v = 0;
    while (j->p < j->end && *j->p >= '0' && *j->p <= '9')
        v = v * 10 + (*j->p++ - '0');
    *out = neg ? -v : v;
    return true;
}

bool jsonSkipValue(Json* j) {
    skipSpace(j);
    if (j->p >= j->end)
        return false;
    const char c = *j->p;
    if (c == '"')
        return readString(j, NULL, NULL);
    if (c == '{' || c == '[') {
        const char close = c == '{' ? '}' : ']';
        j->p++;
        skipSpace(j);
        if (j->p < j->end && *j->p == close) {
            j->p++;
            return true;
        }
        for (;;) {
            if (c == '{') {
                if (!readString(j, NULL, NULL) || !expect(j, ':'))
                    return false;
            }
            if (!jsonSkipValue(j))
                return false;
            skipSpace(j);
            if (j->p < j->end && *j->p == ',') {
                j->p++;
                continue;
            }
            return expect(j, close);
        }
    }
    // A number, true, false or null.
    while (j->p < j->end && *j->p != ',' && *j->p != '}' && *j->p != ']' && *j->p != ' ' &&
           *j->p != '\n' && *j->p != '\r' && *j->p != '\t')
        j->p++;
    return true;
}

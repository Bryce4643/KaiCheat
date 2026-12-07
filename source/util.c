// SPDX-License-Identifier: GPL-2.0-only
// The few C library functions the module needs. It links no C library, so
// that nothing of newlib's runtime (its reentrancy state, its TLS) runs in
// the game's threads. The compiler may still emit calls to memcpy, memmove,
// memset and memcmp, which are defined here; the Makefile builds with
// -fno-tree-loop-distribute-patterns so that they do not call themselves.
#include "kc.h"

#ifndef KC_HOST_TEST
KC_HIDDEN void* memcpy(void* restrict dst, const void* restrict src, size_t n) {
    u8* d = dst;
    const u8* s = src;
    if (!(((uintptr_t)d | (uintptr_t)s | n) & 7)) {
        for (size_t i = 0; i < n; i += 8)
            *(u64*)(d + i) = *(const u64*)(s + i);
        return dst;
    }
    for (size_t i = 0; i < n; i++)
        d[i] = s[i];
    return dst;
}

KC_HIDDEN void* memmove(void* dst, const void* src, size_t n) {
    u8* d = dst;
    const u8* s = src;
    if (d == s || !n)
        return dst;
    if (d < s) {
        for (size_t i = 0; i < n; i++)
            d[i] = s[i];
    } else {
        for (size_t i = n; i-- > 0;)
            d[i] = s[i];
    }
    return dst;
}

KC_HIDDEN void* memset(void* dst, int c, size_t n) {
    u8* d = dst;
    if (!(((uintptr_t)d | n) & 7)) {
        u64 v = (u8)c;
        v |= v << 8;
        v |= v << 16;
        v |= v << 32;
        for (size_t i = 0; i < n; i += 8)
            *(u64*)(d + i) = v;
        return dst;
    }
    for (size_t i = 0; i < n; i++)
        d[i] = (u8)c;
    return dst;
}

KC_HIDDEN int memcmp(const void* a, const void* b, size_t n) {
    const u8* x = a;
    const u8* y = b;
    for (size_t i = 0; i < n; i++) {
        if (x[i] != y[i])
            return x[i] < y[i] ? -1 : 1;
    }
    return 0;
}

KC_HIDDEN size_t strlen(const char* s) {
    return kcStrlen(s);
}
#endif

size_t kcStrlen(const char* s) {
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

int kcStrcmp(const char* a, const char* b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (u8)*a - (u8)*b;
}

static char lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

bool kcStrCaseEqN(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (lower(a[i]) != lower(b[i]))
            return false;
        if (!a[i])
            return true;
    }
    return true;
}

void kcStrlcpy(char* dst, const char* src, size_t cap) {
    if (!cap)
        return;
    size_t i = 0;
    for (; i + 1 < cap && src[i]; i++)
        dst[i] = src[i];
    dst[i] = '\0';
}

bool kcIsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

int kcHexValue(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

// ------------------------------------------------------------------ printf

typedef struct {
    char* out;
    size_t cap;
    size_t len;
} Sink;

static void put(Sink* s, char c) {
    if (s->len + 1 < s->cap)
        s->out[s->len] = c;
    s->len++;
}

static void putNumber(Sink* s, u64 v, unsigned base, bool upper, bool negative,
                      int width, bool zero_pad) {
    char tmp[24];
    int n = 0;
    const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    do {
        tmp[n++] = digits[v % base];
        v /= base;
    } while (v);
    int total = n + (negative ? 1 : 0);
    if (negative && zero_pad)
        put(s, '-');
    for (; total < width; total++)
        put(s, zero_pad ? '0' : ' ');
    if (negative && !zero_pad)
        put(s, '-');
    while (n)
        put(s, tmp[--n]);
}

int kcVsnprintf(char* out, size_t cap, const char* fmt, va_list ap) {
    Sink s = {out, cap, 0};
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            put(&s, *fmt);
            continue;
        }
        fmt++;
        bool zero_pad = false;
        bool left = false;
        int width = 0;
        int precision = -1;
        if (*fmt == '-') {
            left = true;
            fmt++;
        }
        if (*fmt == '0') {
            zero_pad = true;
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            while (*fmt >= '0' && *fmt <= '9')
                precision = precision * 10 + (*fmt++ - '0');
        }
        int longs = 0;
        while (*fmt == 'l') {
            longs++;
            fmt++;
        }
        if (*fmt == 'z') {
            longs = 2;
            fmt++;
        }
        switch (*fmt) {
            case 'd':
            case 'i': {
                s64 v = longs ? va_arg(ap, s64) : va_arg(ap, int);
                putNumber(&s, v < 0 ? (u64)(-v) : (u64)v, 10, false, v < 0, width, zero_pad);
                break;
            }
            case 'u':
            case 'x':
            case 'X': {
                u64 v = longs ? va_arg(ap, u64) : va_arg(ap, unsigned);
                putNumber(&s, v, *fmt == 'u' ? 10 : 16, *fmt == 'X', false, width, zero_pad);
                break;
            }
            case 'p':
                put(&s, '0');
                put(&s, 'x');
                putNumber(&s, (u64)(uintptr_t)va_arg(ap, void*), 16, false, false, 0, false);
                break;
            case 'c':
                put(&s, (char)va_arg(ap, int));
                break;
            case 's': {
                const char* str = va_arg(ap, const char*);
                if (!str)
                    str = "(null)";
                int n = 0;
                while (str[n] && (precision < 0 || n < precision))
                    n++;
                if (!left)
                    for (int i = n; i < width; i++)
                        put(&s, ' ');
                for (int i = 0; i < n; i++)
                    put(&s, str[i]);
                if (left)
                    for (int i = n; i < width; i++)
                        put(&s, ' ');
                break;
            }
            case '%':
                put(&s, '%');
                break;
            case '\0':
                fmt--;
                break;
            default:
                put(&s, '%');
                put(&s, *fmt);
                break;
        }
    }
    if (cap)
        out[s.len < cap ? s.len : cap - 1] = '\0';
    return (int)s.len;
}

int kcSnprintf(char* out, size_t cap, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const int n = kcVsnprintf(out, cap, fmt, ap);
    va_end(ap);
    return n;
}

// ------------------------------------------------------------------- lock

void kcLock(u32* lock) {
    for (u32 spins = 0; __atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE); spins++) {
#ifndef KC_HOST_TEST
        if (spins > 200)
            svcSleepThread(20000);
#endif
    }
}

void kcUnlock(u32* lock) {
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
}

// ------------------------------------------------------------------- time

#ifndef KC_HOST_TEST
static u64 tickFrequency(void) {
    u64 f;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return f ? f : 19200000;
}

u64 kcNowTicks(void) {
    return svcGetSystemTick();
}
#else
static u64 tickFrequency(void) {
    return 1000;
}

u64 kcNowTicks(void) {
    return 0;
}
#endif

u64 kcTicksToMs(u64 ticks) {
    return ticks * 1000 / tickFrequency();
}

u64 kcMsToTicks(u64 ms) {
    return ms * tickFrequency() / 1000;
}

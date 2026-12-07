// SPDX-License-Identifier: GPL-2.0-only
// The libnx types that the parser, VM and config code use, for host tests.
#pragma once
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef u32 Result;
typedef u32 Handle;
typedef struct {
    Handle session;
} Service;

#define BIT(n) (1ull << (n))
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
